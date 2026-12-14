#include "http2_pool.h"
#include "http2_connection.h"

#include <algorithm>
#include <list>
#include <map>
#include <mutex>
#include <tuple>

namespace http::h2
{
namespace
{
using tcp = asio::ip::tcp;
using timer = asio::steady_timer;

struct origin
{
    std::string host, port, ca, cert, key;
    bool tls;
    protocol_policy policy;
    std::size_t connections, streams;
    std::chrono::milliseconds idle;

    explicit origin(const request &r)
        : host(r.host), port(r.port), ca(r.ca_file), cert(r.cert_file), key(r.key_file),
          tls(r.tls), policy(r.policy), connections(r.max_connections), streams(r.max_streams), idle(r.idle_timeout) {}

    bool operator<(const origin &rhs) const
    {
        return std::tie(host, port, ca, cert, key, tls, policy, connections, streams, idle)
             < std::tie(rhs.host, rhs.port, rhs.ca, rhs.cert, rhs.key, rhs.tls, rhs.policy, rhs.connections, rhs.streams, rhs.idle);
    }
};

struct dial
{
    explicit dial(asio::any_io_executor ex) : resolver(ex), socket(std::make_shared<tcp::socket>(ex)) {}
    tcp::resolver resolver;
    std::shared_ptr<tcp::socket> socket;
    std::shared_ptr<tls_stream> ssl;
    protocol alpn = protocol::none;
    bool stopped = false;

    void stop()
    {
        stopped = true;
        resolver.cancel();
        asio::error_code ec;
        (ssl ? ssl->next_layer() : *socket).close(ec);
    }

    asio::awaitable<bool> connect(const origin &key, bool http1_only)
    {
        if (stopped)
            co_return false;
        auto addresses = co_await resolver.async_resolve(key.host, key.port, asio::use_awaitable);
        if (stopped)
            co_return false;
        co_await asio::async_connect(*socket, addresses, asio::use_awaitable);
        if (stopped || !key.tls)
            co_return !stopped && key.policy == protocol_policy::h2c;

        asio::ssl::context ctx(asio::ssl::context::tls_client);
        ctx.set_verify_mode(asio::ssl::verify_peer);
        if (key.ca.empty())
            ctx.set_default_verify_paths();
        else
            ctx.load_verify_file(key.ca);
        if (!key.cert.empty())
            ctx.use_certificate_chain_file(key.cert);
        if (!key.key.empty())
            ctx.use_private_key_file(key.key, asio::ssl::context::pem);

        ssl = std::make_shared<tls_stream>(std::move(*socket), ctx);
        socket.reset();
        ssl->set_verify_callback(asio::ssl::host_name_verification(key.host));
        auto handle = ssl->native_handle();
        std::string_view protocols;
        switch (http1_only ? protocol_policy::http1 : key.policy)
        {
        case protocol_policy::h2: protocols = "\x02h2"; break;
        case protocol_policy::http2_first: protocols = "\x02h2\x08http/1.1"; break;
        case protocol_policy::http1_first: protocols = "\x08http/1.1\x02h2"; break;
        case protocol_policy::http1: protocols = "\x08http/1.1"; break;
        case protocol_policy::h2c: throw asio::system_error(asio::error::invalid_argument);
        }
        asio::error_code ec;
        asio::ip::make_address(key.host, ec);
        if ((ec && !SSL_set_tlsext_host_name(handle, key.host.c_str())) ||
            SSL_set_alpn_protos(handle, reinterpret_cast<const unsigned char *>(protocols.data()),
                                static_cast<unsigned int>(protocols.size())) != 0)
            throw asio::system_error(asio::error::invalid_argument);

        co_await ssl->async_handshake(asio::ssl::stream_base::client, asio::use_awaitable);
        const unsigned char *selected = nullptr;
        unsigned int size = 0;
        SSL_get0_alpn_selected(handle, &selected, &size);
        if (!size)
            co_return false;
        std::string_view name(reinterpret_cast<const char *>(selected), size);
        if (name == "http/1.1")
        {
            alpn = protocol::http1;
            co_return false;
        }
        if (name != "h2")
            throw asio::system_error(asio::error::operation_not_supported);
        alpn = protocol::h2;
        if (http1_only || key.policy == protocol_policy::http1 || SSL_version(handle) < TLS1_2_VERSION)
            throw asio::system_error(asio::error::operation_not_supported);
        co_return true;
    }
};

struct ticket
{
    ticket(asio::any_io_executor ex, std::shared_ptr<request> req)
        : value(std::move(req)), signal(ex, timer::time_point::max())
    {
        if (value->timeout.count() > 0)
            signal.expires_after(value->timeout);
    }

    std::shared_ptr<request> value;
    timer signal;
    std::weak_ptr<connection> stream;
    std::shared_ptr<dial> fallback;
    enum class phase { connecting, waiting, active, cancelling, done } state = phase::waiting;
    bool retried = false;

    void finish(asio::error_code ec)
    {
        if (state == phase::done)
            return;
        if (state != phase::cancelling)
            value->ec = ec;
        state = phase::done;
        signal.cancel();
    }
};

using job = std::shared_ptr<ticket>;

struct slot
{
    std::shared_ptr<connection> session;
    protocol alpn;
    std::shared_ptr<timer> expiry;
};

struct bucket : std::enable_shared_from_this<bucket>
{
    enum class mode { pooled, isolated, pinned };
    bucket(asio::any_io_executor executor, origin dest, mode use)
        : strand(asio::make_strand(executor)), key(std::move(dest)), usage(use) {}

    asio::strand<asio::any_io_executor> strand;
    origin key;
    mode usage;
    std::list<job> pending;
    std::list<slot> sessions;
    std::shared_ptr<dial> opening;

    void fail_waiters(asio::error_code ec, protocol alpn)
    {
        for (auto &j : pending)
        {
            j->value->alpn = alpn;
            j->finish(ec);
        }
        pending.clear();
    }

    void cancel(const job &j, asio::error_code ec)
    {
        if (j->state == ticket::phase::done || j->state == ticket::phase::cancelling)
            return;
        j->value->ec = ec;
        j->state = ticket::phase::cancelling;
        if (auto c = j->stream.lock())
            c->cancel(j->value);
        else
        {
            if (j->fallback)
                j->fallback->stop();
            pending.remove(j);
            j->finish(ec);
            schedule();
        }
    }

    void complete(const job &j, asio::error_code ec, bool unprocessed)
    {
        j->stream.reset();
        auto &r = *j->value;
        if (usage != mode::pinned && j->state == ticket::phase::active && unprocessed && !j->retried &&
            r.replayable && (!r.read_body || r.rewind_body))
        {
            j->retried = true;
            r.alpn = protocol::none;
            r.negotiated_h2 = false;
            j->state = ticket::phase::waiting;
            pending.push_back(j);
        }
        else
            j->finish(ec);
        changed();
    }

    void changed()
    {
        asio::post(strand, [self = shared_from_this()] { self->schedule(); });
    }

    void schedule()
    {
        std::size_t usable = 0;
        bool initializing = false;
        for (auto it = sessions.begin(); it != sessions.end();)
        {
            auto &c = *it->session;
            if (c.draining())
            {
                if (usage == mode::pinned)
                    fail_waiters(c.error() ? c.error() : asio::error::not_connected, it->alpn);
                else if (!c.ready() && c.error())
                    fail_waiters(c.error(), it->alpn);
                if (it->expiry)
                    it->expiry->cancel();
                if (!c.active())
                {
                    c.close();
                    it = sessions.erase(it);
                    continue;
                }
                ++it;
                continue;
            }

            ++usable;
            initializing |= !c.ready();
            // A SETTINGS limit of zero delays requests but completes the handshake.
            if (c.ready() && !pending.empty() && pending.front()->state == ticket::phase::connecting)
            {
                auto j = pending.front();
                pending.pop_front();
                j->value->alpn = it->alpn;
                j->value->negotiated_h2 = true;
                j->finish({});
            }
            while (!pending.empty() && !c.draining() && c.capacity())
            {
                auto j = pending.front();
                pending.pop_front();
                if (j->retried && j->value->rewind_body)
                {
                    try { j->value->rewind_body(); }
                    catch (...)
                    {
                        j->finish(asio::error::fault);
                        continue;
                    }
                }
                j->stream = it->session;
                j->value->alpn = it->alpn;
                j->value->negotiated_h2 = true;
                j->state = ticket::phase::active;
                c.submit(j->value);
            }

            if (c.active() || (!pending.empty() && !c.capacity()))
            {
                if (it->expiry)
                    it->expiry->cancel();
                it->expiry.reset();
            }
            else if (usage != mode::pinned && !it->expiry)
            {
                if (usage == mode::isolated || key.idle.count() <= 0 || !c.ready())
                {
                    c.close();
                    it = sessions.erase(it);
                    --usable;
                    continue;
                }
                it->expiry = std::make_shared<timer>(strand, key.idle);
                it->expiry->async_wait([self = shared_from_this(), conn = it->session, expiry = it->expiry](asio::error_code ec)
                {
                    if (ec)
                        return;
                    for (auto &s : self->sessions)
                        if (s.expiry == expiry && !conn->active())
                        {
                            conn->close();
                            break;
                        }
                });
            }
            ++it;
        }
        if (pending.empty())
        {
            if (opening)
                std::exchange(opening, nullptr)->stop();
        }
        else if (usage == mode::pinned && pending.front()->state != ticket::phase::connecting)
        {
            if (!usable)
                fail_waiters(asio::error::not_connected, protocol::none);
        }
        else if (!opening && !initializing && (usage == mode::pinned || usable < key.connections))
        {
            opening = std::make_shared<dial>(strand);
            asio::co_spawn(strand, establish(shared_from_this(), opening), asio::detached);
        }
    }

    static asio::awaitable<void> establish(std::shared_ptr<bucket> self, std::shared_ptr<dial> d, job h1 = {})
    {
        bool h2 = false;
        asio::error_code ec;
        try { h2 = co_await d->connect(self->key, !!h1); }
        catch (const asio::system_error &e) { ec = e.code(); }
        if (d->stopped)
            co_return;
        if (h1)
        {
            h1->value->alpn = d->alpn;
            if (!ec)
                h1->value->fallback = std::move(d->ssl);
            h1->finish(ec);
            co_return;
        }
        self->opening.reset();
        if (ec)
        {
            self->fail_waiters(ec, d->alpn);
            co_return;
        }
        if (!h2)
        {
            // HTTP/1.1 cannot multiplex. Each remaining caller needs its own TLS stream.
            while (!self->pending.empty())
            {
                auto j = self->pending.front();
                self->pending.pop_front();
                if (self->key.policy == protocol_policy::h2)
                    j->finish(asio::error::operation_not_supported);
                else if (d->socket)
                {
                    j->value->plain_fallback = std::move(d->socket);
                    j->finish({});
                }
                else if (d->ssl)
                {
                    j->value->alpn = d->alpn;
                    j->value->fallback = std::move(d->ssl);
                    j->finish({});
                }
                else
                {
                    j->fallback = std::make_shared<dial>(self->strand);
                    asio::co_spawn(self->strand, establish(self, j->fallback, j), asio::detached);
                }
            }
            co_return;
        }
        auto c = std::make_shared<connection>(self->strand, d->socket, d->ssl, [weak = self->weak_from_this()]
        {
            if (auto owner = weak.lock())
                owner->changed();
        }, self->key.streams);
        self->sessions.push_back({c, d->alpn, {}});
        for (auto &j : self->pending)
            j->value->alpn = d->alpn;
        c->start();
    }

    static asio::awaitable<void> run(std::shared_ptr<bucket> self, job j)
    {
        auto weak = self->weak_from_this();
        auto target = std::weak_ptr<ticket>(j);
        if (j->value->stop.stop_requested() || (co_await asio::this_coro::cancellation_state).cancelled() != asio::cancellation_type::none)
        {
            j->finish(asio::error::operation_aborted);
            co_return;
        }
        std::stop_callback stop(j->value->stop, [weak, target]
        {
            if (auto owner = weak.lock())
                asio::post(owner->strand, [owner, target]
                {
                    if (auto t = target.lock())
                        owner->cancel(t, asio::error::operation_aborted);
                });
        });
        j->value->complete = [weak, target](asio::error_code ec, bool unprocessed)
        {
            if (auto owner = weak.lock())
                if (auto t = target.lock())
                    owner->complete(t, ec, unprocessed);
        };
        self->pending.push_back(j);
        self->schedule();
        if (j->state != ticket::phase::done)
        {
            asio::error_code ec;
            co_await j->signal.async_wait(asio::redirect_error(asio::use_awaitable, ec));
            if (j->state != ticket::phase::done)
            {
                self->cancel(j, ec ? ec : asio::error::timed_out);
                if (j->state != ticket::phase::done)
                {
                    // A suspended consumer still owns a view into this request.
                    co_await asio::this_coro::reset_cancellation_state(asio::disable_cancellation());
                    j->signal.expires_at(timer::time_point::max());
                    co_await j->signal.async_wait(asio::redirect_error(asio::use_awaitable, ec));
                }
            }
        }
        j->value->complete = {};
    }
};

struct registry : asio::execution_context::service
{
    static inline asio::execution_context::id id;
    explicit registry(asio::execution_context &ctx) : service(ctx) {}

    struct index
    {
        std::mutex mutex;
        std::map<origin, std::weak_ptr<bucket>> pools;
    };
    std::shared_ptr<index> entries = std::make_shared<index>();

    void shutdown() override { entries.reset(); }

    std::shared_ptr<bucket> get(asio::any_io_executor ex, origin key)
    {
        std::lock_guard lock(entries->mutex);
        auto &ref = entries->pools[key];
        auto pool = ref.lock();
        if (!pool)
        {
            pool = std::shared_ptr<bucket>(new bucket(ex, std::move(key), bucket::mode::pooled), [weak = std::weak_ptr<index>(entries)](bucket *p)
            {
                if (auto map = weak.lock())
                {
                    std::lock_guard cleanup(map->mutex);
                    auto it = map->pools.find(p->key);
                    if (it != map->pools.end() && it->second.expired())
                        map->pools.erase(it);
                }
                delete p;
            });
            ref = pool;
        }
        return pool;
    }
};
}

struct session
{
    explicit session(std::shared_ptr<bucket> owner) : pool(std::move(owner)) {}
    std::shared_ptr<bucket> pool;

    ~session()
    {
        asio::post(pool->strand, [owner = pool]
        {
            for (auto &s : owner->sessions)
                s.session->close();
        });
    }
};

asio::awaitable<std::shared_ptr<session>> async_connect(std::shared_ptr<request> req)
{
    req->ec.clear();
    req->fallback.reset();
    req->plain_fallback.reset();
    req->alpn = protocol::none;
    req->negotiated_h2 = false;
    if (!req->max_streams)
    {
        req->ec = asio::error::invalid_argument;
        co_return nullptr;
    }
    auto ex = co_await asio::this_coro::executor;
    auto pool = std::make_shared<bucket>(ex, origin(*req), bucket::mode::pinned);
    auto pinned = std::make_shared<session>(pool);
    auto j = std::make_shared<ticket>(pool->strand, req);
    j->state = ticket::phase::connecting;
    co_await asio::co_spawn(pool->strand, bucket::run(pool, std::move(j)), asio::use_awaitable);
    if (!req->negotiated_h2)
        co_return nullptr;
    co_return pinned;
}

asio::awaitable<void> async_send(std::shared_ptr<request> req, std::shared_ptr<session> pinned)
{
    req->ec.clear();
    req->fallback.reset();
    req->plain_fallback.reset();
    req->alpn = protocol::none;
    req->negotiated_h2 = false;
    auto ex = co_await asio::this_coro::executor;
    std::shared_ptr<bucket> pool;
    if (pinned)
    {
        pool = pinned->pool;
        if (req->host != pool->key.host || req->port != pool->key.port || req->tls != pool->key.tls)
        {
            req->ec = asio::error::invalid_argument;
            co_return;
        }
    }
    else if (!req->max_connections || !req->max_streams)
    {
        req->ec = asio::error::invalid_argument;
        co_return;
    }
    else if (req->isolated)
        pool = std::make_shared<bucket>(ex, origin(*req), bucket::mode::isolated);
    else
        pool = asio::use_service<registry>(ex.context()).get(ex, origin(*req));
    auto j = std::make_shared<ticket>(pool->strand, std::move(req));
    co_await asio::co_spawn(pool->strand, bucket::run(pool, std::move(j)), asio::use_awaitable);
}

void close_idle(asio::execution_context &ctx)
{
    auto entries = asio::use_service<registry>(ctx).entries;
    std::vector<std::shared_ptr<bucket>> pools;
    {
        std::lock_guard lock(entries->mutex);
        pools.reserve(entries->pools.size());
        for (auto &[key, ref] : entries->pools)
            if (auto pool = ref.lock())
                pools.push_back(std::move(pool));
    }
    for (auto &pool : pools)
        asio::post(pool->strand, [pool]
        {
            if (!pool->pending.empty())
                return;
            for (auto &s : pool->sessions)
                if (!s.session->active())
                {
                    if (s.expiry)
                        s.expiry->cancel();
                    s.session->close();
                }
        });
}
}

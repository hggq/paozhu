#include "wire_buffer_pool.h"

#include <algorithm>
#include <new>

namespace orm::wire
{

wire_buffer_pool::wire_buffer_pool(std::size_t capacity)
{
    if (capacity == 0)
        capacity = 1;
    cells_.reserve(capacity);
    for (std::size_t i = 0; i < capacity; ++i)
    {
        auto slot = std::make_unique<cell>(i + 1);
        slot->node = std::make_unique<wire_node>();
        cells_.push_back(std::move(slot));
    }
    enqueue_pos_.store(capacity, std::memory_order_release);
}

wire_buffer_pool::~wire_buffer_pool() = default;

std::unique_ptr<wire_node> wire_buffer_pool::acquire()
{
    for (unsigned int attempt = 0; attempt < 8; ++attempt)
    {
        const std::size_t pos = dequeue_pos_.load(std::memory_order_relaxed);
        cell &slot = *cells_[pos % cells_.size()];
        std::size_t sequence = slot.sequence.load(std::memory_order_acquire);
        const std::intptr_t difference = static_cast<std::intptr_t>(sequence) -
                                        static_cast<std::intptr_t>(pos);
        if (difference == 1 &&
            slot.sequence.compare_exchange_weak(sequence, pos + 2,
                                                 std::memory_order_acq_rel,
                                                 std::memory_order_acquire))
        {
            auto node = std::move(slot.node);
            slot.sequence.store(pos + cells_.size(), std::memory_order_release);
            dequeue_pos_.fetch_add(1, std::memory_order_release);
            return node;
        }
        if (difference < 0)
            break;
    }
    return std::make_unique<wire_node>();
}

void wire_buffer_pool::release(std::unique_ptr<wire_node> &&node) noexcept
{
    if (!node)
        return;

    for (unsigned int attempt = 0; attempt < 8; ++attempt)
    {
        const std::size_t pos = enqueue_pos_.load(std::memory_order_relaxed);
        cell &slot = *cells_[pos % cells_.size()];
        std::size_t sequence = slot.sequence.load(std::memory_order_acquire);
        const std::intptr_t difference = static_cast<std::intptr_t>(sequence) -
                                        static_cast<std::intptr_t>(pos);
        if (difference == 0 &&
            slot.sequence.compare_exchange_weak(sequence, pos + 2,
                                                 std::memory_order_acq_rel,
                                                 std::memory_order_acquire))
        {
            node->used = 0;
            node->next = nullptr;
            slot.node = std::move(node);
            slot.sequence.store(pos + 1, std::memory_order_release);
            enqueue_pos_.fetch_add(1, std::memory_order_release);
            return;
        }
        if (difference < 0)
            return;
    }
}

wire_buffer_pool &wire_buffer_pool::instance()
{
    static wire_buffer_pool pool;
    return pool;
}

wire_node_chain::~wire_node_chain()
{
    release();
}

wire_node_chain::wire_node_chain(wire_node_chain &&other) noexcept
    : pool_(other.pool_), head_(other.head_), tail_(other.tail_), total_bytes_(other.total_bytes_)
{
    other.pool_       = nullptr;
    other.head_       = nullptr;
    other.tail_       = nullptr;
    other.total_bytes_ = 0;
}

wire_node_chain &wire_node_chain::operator=(wire_node_chain &&other) noexcept
{
    if (this != &other)
    {
        release();
        pool_        = other.pool_;
        head_        = other.head_;
        tail_        = other.tail_;
        total_bytes_ = other.total_bytes_;

        other.pool_        = nullptr;
        other.head_        = nullptr;
        other.tail_        = nullptr;
        other.total_bytes_ = 0;
    }
    return *this;
}

bool wire_node_chain::ensure_tail()
{
    if (tail_ && tail_->used < node_bytes)
        return true;
    append(pool_ ? pool_->acquire() : std::make_unique<wire_node>());
    return true;
}

void wire_node_chain::append(std::unique_ptr<wire_node> &&node)
{
    if (!node)
        return;
    if (pool_ == nullptr)
        pool_ = &wire_buffer_pool::instance();
    wire_node *new_node = node.release();
    new_node->next    = nullptr;
    if (tail_)
        tail_->next = new_node;
    else
        head_ = new_node;
    tail_ = new_node;
}

void wire_node_chain::commit(std::size_t bytes)
{
    tail_->used += bytes;
    total_bytes_ += bytes;
}

void wire_node_chain::release() noexcept
{
    wire_node *node = head_;
    while (node)
    {
        wire_node *next = node->next;
        if (pool_)
            pool_->release(std::unique_ptr<wire_node>(node));
        else
            delete node;
        node = next;
    }
    head_        = nullptr;
    tail_        = nullptr;
    total_bytes_ = 0;
}

wire_byte_cursor::wire_byte_cursor(const wire_node_chain &chain) noexcept : node_(chain.head()) {}

bool wire_byte_cursor::read(std::uint8_t &value) noexcept
{
    if (!node_ || offset_ >= node_->used)
        return false;
    value = node_->bytes[offset_++];
    return true;
}

bool wire_byte_cursor::read(void *destination, std::size_t size) noexcept
{
    auto *out = static_cast<std::uint8_t *>(destination);
    while (size != 0)
    {
        if (!node_ || offset_ >= node_->used)
            return false;
        const std::size_t count = std::min(size, node_->used - offset_);
        if (out)
            std::copy_n(node_->bytes.data() + offset_, count, out);
        offset_ += count;
        if (out)
            out += count;
        size -= count;
        if (offset_ == node_->used)
        {
            node_ = node_->next;
            offset_ = 0;
        }
    }
    return true;
}

bool wire_byte_cursor::skip(std::size_t size) noexcept
{
    return read(nullptr, size);
}

}// namespace orm::wire

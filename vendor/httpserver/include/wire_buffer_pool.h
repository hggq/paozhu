#ifndef PAOZHU_WIRE_BUFFER_POOL_H
#define PAOZHU_WIRE_BUFFER_POOL_H

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace orm::wire
{

inline constexpr std::size_t node_bytes = 8192;

struct wire_node
{
    std::array<std::uint8_t, node_bytes> bytes;
    std::size_t used = 0;
    wire_node *next = nullptr;

    wire_node() noexcept {}
};

class wire_buffer_pool
{
  public:
    // 首版容量固定；未来扩容须暂停取还、加锁 resize，并将头尾重置为 0。
    explicit wire_buffer_pool(std::size_t capacity = 4096);
    ~wire_buffer_pool();

    wire_buffer_pool(const wire_buffer_pool &)            = delete;
    wire_buffer_pool &operator=(const wire_buffer_pool &) = delete;

    std::unique_ptr<wire_node> acquire();
    void release(std::unique_ptr<wire_node> &&node) noexcept;

    std::size_t capacity() const noexcept { return cells_.size(); }

    static wire_buffer_pool &instance();

  private:
    struct cell
    {
        std::atomic<std::size_t> sequence;
        std::unique_ptr<wire_node> node;

        explicit cell(std::size_t sequence_value) : sequence(sequence_value) {}
    };

    std::vector<std::unique_ptr<cell>> cells_;
    std::atomic<std::size_t> enqueue_pos_{0};
    std::atomic<std::size_t> dequeue_pos_{0};
};

class wire_node_chain
{
  public:
    wire_node_chain() noexcept = default;
    ~wire_node_chain();

    wire_node_chain(const wire_node_chain &)            = delete;
    wire_node_chain &operator=(const wire_node_chain &) = delete;

    wire_node_chain(wire_node_chain &&other) noexcept;
    wire_node_chain &operator=(wire_node_chain &&other) noexcept;

    void set_pool(wire_buffer_pool *pool) noexcept { pool_ = pool; }
    wire_buffer_pool *pool() const noexcept { return pool_; }

    wire_node *head() const noexcept { return head_; }
    wire_node *tail() const noexcept { return tail_; }
    std::size_t total_bytes() const noexcept { return total_bytes_; }
    bool empty() const noexcept { return head_ == nullptr; }

    bool ensure_tail();
    void append(std::unique_ptr<wire_node> &&node);
    void commit(std::size_t bytes);

    void release() noexcept;

  private:
    wire_buffer_pool *pool_ = nullptr;
    wire_node *head_        = nullptr;
    wire_node *tail_        = nullptr;
    std::size_t total_bytes_ = 0;
};

class wire_byte_cursor
{
  public:
    explicit wire_byte_cursor(const wire_node_chain &chain) noexcept;

    bool read(std::uint8_t &value) noexcept;
    bool read(void *destination, std::size_t size) noexcept;
    bool skip(std::size_t size) noexcept;
    const wire_node *node() const noexcept { return node_; }
    std::size_t offset() const noexcept { return offset_; }

  private:
    const wire_node *node_;
    std::size_t offset_ = 0;
};

}// namespace orm::wire

#endif

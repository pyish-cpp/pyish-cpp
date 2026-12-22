#pragma once

// Python's multiprocessing.shared_memory: a block of memory that several processes have mapped.
//
//     using multiprocessing::shared_memory::SharedMemory;
//     SharedMemory shm({.create = true, .size = 1 << 20});
//     shm.buf()[0] = 7;                             // a std::span of bytes
//     SharedMemory same({.name = shm.name()});      // in this process or another
//     shm.unlink();                                 // the name is gone; the memory is not, yet
//
// The memory is freed once the block has no name and no process has it open. There is no
// resource tracker: only unlink() removes a name, so one that is never unlinked (because its
// process was killed, say) stays until the machine restarts. To rule that out, unlink the block
// as soon as it is created, and give other processes its descriptor instead of its name:
//
//     SharedMemory shm({.create = true, .size = size});
//     shm.unlink();
//     multiprocessing::reduction::send_handle(conn, shm.fileno());
//     // and in the other process:
//     SharedMemory shm = SharedMemory::from_fd(multiprocessing::reduction::recv_handle(conn));
//
// Many threads may use a SharedMemory at once, but close(), like moving or destroying it, must
// not run while others use it or its buf().

#include <pyish/builtins/builtins.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace pyish::multiprocessing::shared_memory {

struct SharedMemoryOptions {
    // The block's name, without a '/' (on macOS, at most 30 bytes). One is made up for a new
    // block if it is not given.
    std::optional<std::string> name = std::nullopt;
    // Whether to make a new block (FileExistsError if there is one of that name) or to open
    // the one there is (FileNotFoundError if there is none).
    bool create = false;
    // Of a new block, in bytes; not used otherwise.
    std::int64_t size = 0;
};

class SharedMemory : public object<SharedMemory> {
public:
    explicit SharedMemory(const SharedMemoryOptions& options);
    // The block a descriptor is of: one inherited from the parent process, or received with
    // reduction::recv_handle. The SharedMemory owns the descriptor from then on, and closes it
    // (at once, if this raises): do not close it as well. The block has no name() here, and its
    // size() is what the system says, so on macOS whole pages.
    static SharedMemory from_fd(int fd);

    SharedMemory(SharedMemory&& other) noexcept;
    SharedMemory& operator=(SharedMemory&& other) noexcept;
    // Closes the block, and does not unlink it.
    ~SharedMemory();

    // The memory, which starts as zeros; empty once closed. Not to be used after close().
    [[nodiscard]] std::span<std::uint8_t> buf() const noexcept { return {data_, mapped_}; }
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    // At least the size asked for: macOS rounds it up to whole pages.
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    // To pass to another process; it stays this object's. -1 once closed.
    [[nodiscard]] int fileno() const noexcept { return fd_; }

    // Ends this object's use of the block.
    void close() noexcept;
    // Removes the block's name, for all processes: once, by one of them. Those that have it
    // open keep it.
    void unlink();

    SharedMemory& __enter__() noexcept { return *this; }
    void __exit__() noexcept { close(); }
    str __repr__() const;

private:
    SharedMemory() = default;
    void map();

    std::string name_;
    int fd_ = -1;
    std::uint8_t* data_ = nullptr;
    std::size_t mapped_ = 0;
    std::size_t size_ = 0;
};

} // namespace pyish::multiprocessing::shared_memory

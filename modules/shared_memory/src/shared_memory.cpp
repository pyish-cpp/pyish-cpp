// Python's multiprocessing.shared_memory (see the header), on POSIX shared memory.
#include <pyish/multiprocessing/shared_memory.h>

#include <pyish/detail/os.h>

#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <random>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace pyish::multiprocessing::shared_memory {

namespace os = pyish::detail::os;

namespace {

int open_shared(const std::string& path, int flags) {
    for (;;) {
        const int fd = ::shm_open(path.c_str(), flags, 0600);  // close-on-exec, by POSIX
        if (fd >= 0 || errno != EINTR) return fd;
    }
}

// As Python's names: psm_ and 8 hexadecimal digits.
std::string random_name() {
    std::random_device random;
    char name[16];
    std::snprintf(name, sizeof name, "psm_%08x", static_cast<unsigned>(random()));
    return name;
}

// Gives a new block its size. 0, or an errno.
int allocate(int fd, off_t size) {
#if defined(__APPLE__)
    return ::ftruncate(fd, size) == 0 ? 0 : errno;
#else
    // Not ftruncate alone, as Python: that succeeds when there is not enough memory (Docker
    // gives /dev/shm 64 MB), and the first use of what is missing is then a SIGBUS.
    int err;
    do {
        err = ::posix_fallocate(fd, 0, size);
    } while (err == EINTR);
    return err;
#endif
}

} // namespace

SharedMemory::SharedMemory(const SharedMemoryOptions& options) {
    if (options.size < 0) throw ValueError("'size' must be a positive integer");
    if (options.create && options.size == 0) throw ValueError("'size' must be a positive number different from zero");
    if (!options.name && !options.create) throw ValueError("'name' can only be None if create=True");
    if (options.name && options.name->find('\0') != std::string::npos) throw ValueError("embedded null character");

    const int flags = O_RDWR | (options.create ? O_CREAT | O_EXCL : 0);
    do {
        name_ = options.name ? *options.name : random_name();
        fd_ = open_shared("/" + name_, flags);
    } while (fd_ < 0 && errno == EEXIST && !options.name);
    if (fd_ < 0) {
        const std::string path = "/" + name_;
        os::raise_os_error(errno, &path);
    }
    try {
        if (options.create) {
            if (const int err = allocate(fd_, static_cast<off_t>(options.size)); err != 0) os::raise_os_error(err);
        }
        map();
    } catch (...) {
        if (options.create) ::shm_unlink(("/" + name_).c_str());
        close();
        throw;
    }
}

SharedMemory SharedMemory::from_fd(int fd) {
    if (fd < 0) throw ValueError("invalid handle");
    SharedMemory shm;
    shm.fd_ = fd;
    os::set_cloexec(fd);
    shm.map();  // if it fails, shm closes fd
    return shm;
}

void SharedMemory::map() {
    struct stat info;
    if (::fstat(fd_, &info) != 0) os::raise_os_error(errno);
    size_ = static_cast<std::size_t>(info.st_size);
    if (size_ == 0) throw ValueError("cannot mmap an empty file");
    void* const at = ::mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
    if (at == MAP_FAILED) os::raise_os_error(errno);
    data_ = static_cast<std::uint8_t*>(at);
    mapped_ = size_;
}

SharedMemory::SharedMemory(SharedMemory&& other) noexcept
    : name_(std::move(other.name_)), fd_(std::exchange(other.fd_, -1)), data_(std::exchange(other.data_, nullptr)),
      mapped_(std::exchange(other.mapped_, 0)), size_(std::exchange(other.size_, 0)) {
    other.name_.clear();
}

SharedMemory& SharedMemory::operator=(SharedMemory&& other) noexcept {
    if (this != &other) {
        close();
        name_ = std::move(other.name_);
        other.name_.clear();
        fd_ = std::exchange(other.fd_, -1);
        data_ = std::exchange(other.data_, nullptr);
        mapped_ = std::exchange(other.mapped_, 0);
        size_ = std::exchange(other.size_, 0);
    }
    return *this;
}

SharedMemory::~SharedMemory() { close(); }

void SharedMemory::close() noexcept {
    if (data_) ::munmap(data_, mapped_);
    data_ = nullptr;
    mapped_ = 0;
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
}

void SharedMemory::unlink() {
    if (name_.empty()) return;
    const std::string path = "/" + name_;
    if (::shm_unlink(path.c_str()) != 0) os::raise_os_error(errno, &path);
}

str SharedMemory::__repr__() const {
    return str("SharedMemory(" + str(name_).repr().utf8() + ", size=" + std::to_string(size_) + ")");
}

} // namespace pyish::multiprocessing::shared_memory

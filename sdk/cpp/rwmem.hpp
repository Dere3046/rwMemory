// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 dere3046
 */

#ifndef RWMEM_SDK_HPP
#define RWMEM_SDK_HPP

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <type_traits>
#include <unistd.h>
#include <utility>
#include <vector>

namespace rwmem {

static constexpr uint32_t SC_CMD_HELLO = 0x1000;
static constexpr unsigned long SC_MAGIC = 0x53434831UL;
static constexpr int SC_SOCK_PROTO = 0x53;
static constexpr int SC_SOCK_LEVEL = 0x5343;
static constexpr int SC_SOCK_OPT_HELLO = 0x1000;
static constexpr unsigned long RWMEM_SOCK_IOC_CALL = 0xC0705201UL;
static constexpr size_t RWMEM_KEY_MAX = 64;

static constexpr uint32_t RWMEM_CMD_OPEN = 0x1001;
static constexpr uint32_t RWMEM_CMD_READ = 0x1002;
static constexpr uint32_t RWMEM_CMD_WRITE = 0x1003;
static constexpr uint32_t RWMEM_CMD_CLOSE = 0x1004;

static constexpr uint32_t RWMEM_CMD_PID_LIST = 0x1100;
static constexpr uint32_t RWMEM_CMD_QUERY_MAPS = 0x1101;
static constexpr uint32_t RWMEM_CMD_GET_CMDLINE = 0x1102;
static constexpr uint32_t RWMEM_CMD_FIND_PID = 0x1103;
static constexpr uint32_t RWMEM_CMD_PAGE_INFO = 0x1104;

static constexpr uint32_t RWMEM_CMD_READ_FORCE = 0x1200;
static constexpr uint32_t RWMEM_CMD_WRITE_FORCE = 0x1201;
static constexpr uint32_t RWMEM_CMD_VECTOR = 0x1202;

static constexpr uint32_t RWMEM_CMD_REMAP = 0x1400;
static constexpr uint32_t RWMEM_CMD_GET_BASE = 0x1500;
static constexpr uint32_t RWMEM_CMD_TOUCH = 0x1600;
static constexpr uint32_t RWMEM_CMD_DMABUF = 0x1700;
static constexpr uint32_t RWMEM_CMD_IOMAP_READ = 0x1800;
static constexpr uint32_t RWMEM_CMD_IOMAP_WRITE = 0x1801;

static constexpr size_t RWMEM_MAX_TRANSFER = 16UL << 20;
static constexpr size_t RWMEM_IOMAP_MAX = 1UL << 20;
static constexpr size_t RWMEM_MAP_PATH_MAX = 256;

enum class MemType : int {
	Normal = 0,
	NormalTagged = 1,
	NormalNc = 2,
	NormalWt = 3,
	DeviceNgnrne = 4,
	DeviceNgnre = 5,
	DeviceGre = 6,
	NormalIncOwb = 7,
};

enum class TouchCmd : int {
	Down = 0,
	Move = 1,
	Up = 2,
	Info = 3,
	Block = 4,
};

struct TouchInfo {
	int max_x = 0;
	int max_y = 0;
	int num_slots = 0;
};

struct SwipeSpec {
	int from_x = 0;
	int from_y = 0;
	int to_x = 0;
	int to_y = 0;
	unsigned int steps = 10;
	unsigned int duration_ms = 200;
	int slot = -1;
};

struct SockReq {
	char key[RWMEM_KEY_MAX];
	unsigned int cmd;
	unsigned int pad;
	unsigned long a0;
	unsigned long a1;
	unsigned long a2;
	unsigned long a3;
	long ret;
};

static_assert(sizeof(SockReq) == 112, "SockReq ABI mismatch");

enum class VecMode : int {
	Read = 0,
	Write = 1,
};

struct RemapArg {
	int handle;
	unsigned long src_vaddr;
	unsigned long dst_vaddr;
	size_t size;
	int writable;
};

struct BaseArg {
	int handle;
	unsigned long out;
	char name[64];
};

struct TouchArg {
	int cmd;
	int x;
	int y;
	int slot;
};

struct DmabufArg {
	int handle;
	unsigned long vaddr;
	size_t size;
	int out_fd;
};

struct MapEntry {
	unsigned long start;
	unsigned long end;
	unsigned long flags;
	char path[RWMEM_MAP_PATH_MAX];

	std::string path_str() const
	{
		size_t n = strnlen(path, sizeof(path));
		return std::string(path, n);
	}
};

struct Iovec {
	unsigned long vaddr;
	unsigned long size;
	unsigned long buf;
};

struct CmdlineRange {
	unsigned long arg_start;
	unsigned long arg_end;
};

struct FindPidArg {
	char name[64];
	int start;
	int pid;
};

struct PageInfo {
	unsigned long pa;
	unsigned long pfn;
	unsigned long page;
	unsigned long flags;
	unsigned long compound_head;
	int refcount;
	int mapcount;
	unsigned int page_type;
};

struct PageArg {
	int handle;
	unsigned long vaddr;
	PageInfo info;
};

struct IomapArg {
	int handle;
	unsigned long vaddr;
	unsigned long pa;
	unsigned long buf;
	size_t size;
	int type;
};

static_assert(sizeof(MapEntry) == 280, "MapEntry ABI mismatch");
static_assert(sizeof(FindPidArg) == 72, "FindPidArg ABI mismatch");

struct Status {
	int err = 0;

	bool ok() const { return err == 0; }
	explicit operator bool() const { return ok(); }
};

template <typename T>
struct Result {
	T value{};
	int err = 0;

	bool ok() const { return err == 0; }
	explicit operator bool() const { return ok(); }

	static Result<T> success(T v) { return Result<T>{std::move(v), 0}; }
	static Result<T> failure(int e) { return Result<T>{T{}, e < 0 ? e : -e}; }
};

inline std::vector<long> default_slots()
{
	return {249, 42, 18, 415};
}

struct HandshakeConfig {
	std::string key = "rwmem";
	std::vector<long> slots = default_slots();
	unsigned long magic = SC_MAGIC;
};

inline Result<long> probe_handshake(const std::vector<long> &slots,
				    unsigned long magic,
				    const std::function<long(long)> &probe)
{
	if (slots.empty()) {
		return Result<long>::failure(-EINVAL);
	}
	for (long slot : slots) {
		if (probe(slot) == static_cast<long>(magic)) {
			return Result<long>::success(slot);
		}
	}
	return Result<long>::failure(-ENOENT);
}

class Transport {
public:
	virtual ~Transport() = default;
	virtual long raw_call(uint32_t cmd, uintptr_t a0, uintptr_t a1,
			      uintptr_t a2, uintptr_t a3) const = 0;
};

class SyscallTransport final : public Transport {
public:
	SyscallTransport(long slot, std::string key)
		: slot_(slot), key_(std::move(key))
	{
	}

	static Result<std::unique_ptr<SyscallTransport>>
	connect(const HandshakeConfig &cfg)
	{
		if (cfg.key.find('\0') != std::string::npos) {
			return Result<std::unique_ptr<SyscallTransport>>::failure(-EINVAL);
		}
		auto found = probe_handshake(cfg.slots, cfg.magic, [&](long cand) -> long {
			long ret = ::syscall(cand, cfg.key.c_str(),
					     static_cast<unsigned long>(SC_CMD_HELLO),
					     0UL, 0UL, 0UL, 0UL);
			if (ret == -1) {
				return -errno;
			}
			return ret;
		});
		if (!found) {
			return Result<std::unique_ptr<SyscallTransport>>::failure(found.err);
		}
		return Result<std::unique_ptr<SyscallTransport>>::success(
			std::make_unique<SyscallTransport>(found.value, cfg.key));
	}

	static Result<std::unique_ptr<SyscallTransport>>
	connect(std::string key, std::vector<long> slots = default_slots())
	{
		HandshakeConfig cfg;
		cfg.key = std::move(key);
		cfg.slots = std::move(slots);
		return connect(cfg);
	}

	long slot() const { return slot_; }

	long raw_call(uint32_t cmd, uintptr_t a0, uintptr_t a1,
		      uintptr_t a2, uintptr_t a3) const override
	{
		long ret = ::syscall(slot_, key_.c_str(),
				     static_cast<unsigned long>(cmd),
				     static_cast<unsigned long>(a0),
				     static_cast<unsigned long>(a1),
				     static_cast<unsigned long>(a2),
				     static_cast<unsigned long>(a3));
		if (ret == -1) {
			return -errno;
		}
		return ret;
	}

private:
	long slot_;
	std::string key_;
};

struct SockConfig {
	std::string key = "rwmem";
	std::vector<int> families;
	int protocol = SC_SOCK_PROTO;
	unsigned long magic = SC_MAGIC;

	SockConfig()
	{
		for (int fam = 12; fam < 46; fam++) {
			families.push_back(fam);
		}
	}
};

class SockTransport final : public Transport {
public:
	SockTransport(int fd, int family, std::string key)
		: fd_(fd), family_(family), key_(std::move(key))
	{
	}

	SockTransport(const SockTransport &) = delete;
	SockTransport &operator=(const SockTransport &) = delete;

	SockTransport(SockTransport &&other) noexcept
		: fd_(other.fd_), family_(other.family_), key_(std::move(other.key_))
	{
		other.fd_ = -1;
	}

	~SockTransport() override
	{
		if (fd_ >= 0) {
			::close(fd_);
			fd_ = -1;
		}
	}

	static Result<std::unique_ptr<SockTransport>>
	connect(const SockConfig &cfg)
	{
		if (cfg.key.empty() || cfg.key.size() >= RWMEM_KEY_MAX ||
		    cfg.key.find('\0') != std::string::npos || cfg.families.empty()) {
			return Result<std::unique_ptr<SockTransport>>::failure(-EINVAL);
		}
		for (int fam : cfg.families) {
			int fd = ::socket(fam, SOCK_RAW, cfg.protocol);
			if (fd < 0) {
				continue;
			}
			int val = 0;
			socklen_t len = sizeof(val);
			if (::getsockopt(fd, SC_SOCK_LEVEL, SC_SOCK_OPT_HELLO,
					 &val, &len) != 0 ||
			    static_cast<unsigned long>(val) != cfg.magic) {
				::close(fd);
				continue;
			}
			auto tr = std::make_unique<SockTransport>(fd, fam, cfg.key);
			if (tr->raw_call(SC_CMD_HELLO, 0, 0, 0, 0) ==
			    static_cast<long>(cfg.magic)) {
				return Result<std::unique_ptr<SockTransport>>::success(
					std::move(tr));
			}
		}
		return Result<std::unique_ptr<SockTransport>>::failure(-ENOENT);
	}

	int family() const { return family_; }
	int raw_fd() const { return fd_; }

	long raw_call(uint32_t cmd, uintptr_t a0, uintptr_t a1,
		      uintptr_t a2, uintptr_t a3) const override
	{
		SockReq req{};
		std::memcpy(req.key, key_.data(), key_.size());
		req.cmd = cmd;
		req.a0 = static_cast<unsigned long>(a0);
		req.a1 = static_cast<unsigned long>(a1);
		req.a2 = static_cast<unsigned long>(a2);
		req.a3 = static_cast<unsigned long>(a3);
		if (::ioctl(fd_, RWMEM_SOCK_IOC_CALL, &req) < 0) {
			return -errno;
		}
		return req.ret;
	}

private:
	int fd_ = -1;
	int family_ = -1;
	std::string key_;
};

class DmaBuf {
public:
	explicit DmaBuf(int fd = -1) : fd_(fd) {}
	DmaBuf(const DmaBuf &) = delete;
	DmaBuf &operator=(const DmaBuf &) = delete;

	DmaBuf(DmaBuf &&other) noexcept : fd_(other.fd_) { other.fd_ = -1; }
	DmaBuf &operator=(DmaBuf &&other) noexcept
	{
		if (this != &other) {
			reset();
			fd_ = other.fd_;
			other.fd_ = -1;
		}
		return *this;
	}

	~DmaBuf() { reset(); }

	int fd() const { return fd_; }
	bool valid() const { return fd_ >= 0; }

	void reset()
	{
		if (fd_ >= 0) {
			::close(fd_);
			fd_ = -1;
		}
	}

private:
	int fd_;
};

class Process {
public:
	Process() = default;
	Process(const Transport *t, int handle) : transport_(t), handle_(handle) {}

	Process(const Process &) = delete;
	Process &operator=(const Process &) = delete;

	Process(Process &&other) noexcept
		: transport_(other.transport_), handle_(other.handle_)
	{
		other.transport_ = nullptr;
		other.handle_ = -1;
	}

	Process &operator=(Process &&other) noexcept
	{
		if (this != &other) {
			close();
			transport_ = other.transport_;
			handle_ = other.handle_;
			other.transport_ = nullptr;
			other.handle_ = -1;
		}
		return *this;
	}

	~Process() { close(); }

	int handle() const { return handle_; }
	bool valid() const { return transport_ != nullptr && handle_ >= 0; }

	Status close()
	{
		if (!valid()) {
			return Status{0};
		}
		long ret = transport_->raw_call(RWMEM_CMD_CLOSE,
					       static_cast<uintptr_t>(handle_),
					       0, 0, 0);
		transport_ = nullptr;
		handle_ = -1;
		return Status{ret < 0 ? static_cast<int>(ret) : 0};
	}

	Result<size_t> read_bytes(uintptr_t vaddr, void *buf, size_t len) const
	{
		return rw_call(RWMEM_CMD_READ, vaddr, buf, len);
	}

	Result<size_t> write_bytes(uintptr_t vaddr, const void *buf, size_t len) const
	{
		return rw_call(RWMEM_CMD_WRITE, vaddr, const_cast<void *>(buf), len);
	}

	Result<size_t> read_force(uintptr_t vaddr, void *buf, size_t len) const
	{
		return rw_call(RWMEM_CMD_READ_FORCE, vaddr, buf, len);
	}

	Result<size_t> write_force(uintptr_t vaddr, const void *buf, size_t len) const
	{
		return rw_call(RWMEM_CMD_WRITE_FORCE, vaddr, const_cast<void *>(buf), len);
	}

	template <typename T>
	Result<T> read(uintptr_t vaddr) const
	{
		static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
		T val{};
		auto r = read_bytes(vaddr, &val, sizeof(T));
		if (!r) {
			return Result<T>::failure(r.err);
		}
		if (r.value != sizeof(T)) {
			return Result<T>::failure(-EIO);
		}
		return Result<T>::success(val);
	}

	template <typename T>
	Status write(uintptr_t vaddr, const T &val) const
	{
		static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");
		auto r = write_bytes(vaddr, &val, sizeof(T));
		if (!r) {
			return Status{r.err};
		}
		return Status{r.value == sizeof(T) ? 0 : -EIO};
	}

	Result<size_t> vector_read(std::vector<Iovec> &iovs) const
	{
		return vector_call(iovs.data(), iovs.size(), VecMode::Read);
	}

	Result<size_t> vector_write(const std::vector<Iovec> &iovs) const
	{
		return vector_call(const_cast<Iovec *>(iovs.data()), iovs.size(), VecMode::Write);
	}

	Result<std::vector<MapEntry>> query_maps(uintptr_t start, size_t max_entries) const
	{
		if (!valid()) {
			return Result<std::vector<MapEntry>>::failure(-EBADF);
		}
		if (max_entries == 0) {
			return Result<std::vector<MapEntry>>::success({});
		}
		std::vector<MapEntry> out(max_entries);
		long ret = transport_->raw_call(RWMEM_CMD_QUERY_MAPS,
					       static_cast<uintptr_t>(handle_),
					       reinterpret_cast<uintptr_t>(out.data()),
					       max_entries, start);
		if (ret < 0) {
			return Result<std::vector<MapEntry>>::failure(static_cast<int>(ret));
		}
		size_t count = static_cast<size_t>(ret);
		if (count < out.size()) {
			out.resize(count);
		}
		return Result<std::vector<MapEntry>>::success(std::move(out));
	}

	Result<uintptr_t> find_module_base(std::string_view name) const
	{
		if (!valid()) {
			return Result<uintptr_t>::failure(-EBADF);
		}
		if (name.empty()) {
			return Result<uintptr_t>::failure(-EINVAL);
		}
		BaseArg arg{};
		arg.handle = handle_;
		size_t copy_len = name.size() < sizeof(arg.name) - 1 ? name.size() : sizeof(arg.name) - 1;
		std::memcpy(arg.name, name.data(), copy_len);
		long ret = transport_->raw_call(RWMEM_CMD_GET_BASE,
					       reinterpret_cast<uintptr_t>(&arg), 0, 0, 0);
		if (ret < 0) {
			return Result<uintptr_t>::failure(static_cast<int>(ret));
		}
		if (arg.out == 0) {
			return Result<uintptr_t>::failure(-ENOENT);
		}
		return Result<uintptr_t>::success(arg.out);
	}

	Result<std::string> cmdline() const
	{
		if (!valid()) {
			return Result<std::string>::failure(-EBADF);
		}
		CmdlineRange cl{};
		long ret = transport_->raw_call(RWMEM_CMD_GET_CMDLINE,
					       static_cast<uintptr_t>(handle_),
					       reinterpret_cast<uintptr_t>(&cl), 0, 0);
		if (ret < 0) {
			return Result<std::string>::failure(static_cast<int>(ret));
		}
		if (cl.arg_end <= cl.arg_start) {
			return Result<std::string>::success(std::string{});
		}
		size_t len = cl.arg_end - cl.arg_start;
		if (len > 4096) {
			len = 4096;
		}
		return read_cstring(cl.arg_start, len);
	}

	Result<PageInfo> page_info(uintptr_t vaddr) const
	{
		if (!valid()) {
			return Result<PageInfo>::failure(-EBADF);
		}
		PageArg arg{};
		arg.handle = handle_;
		arg.vaddr = vaddr;
		long ret = transport_->raw_call(RWMEM_CMD_PAGE_INFO,
					       reinterpret_cast<uintptr_t>(&arg), 0, 0, 0);
		if (ret < 0) {
			return Result<PageInfo>::failure(static_cast<int>(ret));
		}
		return Result<PageInfo>::success(arg.info);
	}

	Status remap(uintptr_t src_vaddr, uintptr_t dst_vaddr, size_t size, bool writable) const
	{
		if (!valid()) {
			return Status{-EBADF};
		}
		RemapArg arg{};
		arg.handle = handle_;
		arg.src_vaddr = src_vaddr;
		arg.dst_vaddr = dst_vaddr;
		arg.size = size;
		arg.writable = writable ? 1 : 0;
		long ret = transport_->raw_call(RWMEM_CMD_REMAP,
					       reinterpret_cast<uintptr_t>(&arg), 0, 0, 0);
		return Status{ret < 0 ? static_cast<int>(ret) : 0};
	}

	Result<DmaBuf> dmabuf_export(uintptr_t vaddr, size_t size) const
	{
		if (!valid()) {
			return Result<DmaBuf>::failure(-EBADF);
		}
		DmabufArg arg{};
		arg.handle = handle_;
		arg.vaddr = vaddr;
		arg.size = size;
		arg.out_fd = -1;
		long ret = transport_->raw_call(RWMEM_CMD_DMABUF,
					       reinterpret_cast<uintptr_t>(&arg), 0, 0, 0);
		if (ret < 0) {
			return Result<DmaBuf>::failure(static_cast<int>(ret));
		}
		if (arg.out_fd < 0) {
			return Result<DmaBuf>::failure(-EIO);
		}
		return Result<DmaBuf>::success(DmaBuf(arg.out_fd));
	}

	Result<unsigned long> iomap_read(uintptr_t vaddr, void *buf, size_t len,
					 MemType mem_type) const
	{
		return iomap_call(RWMEM_CMD_IOMAP_READ, vaddr, buf, len, mem_type);
	}

	Result<unsigned long> iomap_write(uintptr_t vaddr, const void *buf, size_t len,
					  MemType mem_type) const
	{
		return iomap_call(RWMEM_CMD_IOMAP_WRITE, vaddr,
				  const_cast<void *>(buf), len, mem_type);
	}

	Result<uintptr_t> read_chain(uintptr_t base,
				     const std::vector<uintptr_t> &offsets) const
	{
		uintptr_t addr = base;
		for (uintptr_t off : offsets) {
			auto next = read<uintptr_t>(addr + off);
			if (!next) {
				return Result<uintptr_t>::failure(next.err);
			}
			if (next.value == 0) {
				return Result<uintptr_t>::failure(-ENOENT);
			}
			addr = next.value;
		}
		return Result<uintptr_t>::success(addr);
	}

	Result<std::string> read_cstring(uintptr_t vaddr, size_t max_len) const
	{
		if (max_len == 0) {
			return Result<std::string>::success(std::string{});
		}
		std::vector<char> buf(max_len, 0);
		auto r = read_bytes(vaddr, buf.data(), buf.size());
		if (!r) {
			return Result<std::string>::failure(r.err);
		}
		size_t n = strnlen(buf.data(), r.value);
		return Result<std::string>::success(std::string(buf.data(), n));
	}

	Result<std::vector<uintptr_t>> scan_pattern(uintptr_t start, size_t size,
						    const std::vector<uint8_t> &pattern,
						    const std::vector<uint8_t> &mask) const
	{
		if (pattern.empty() || pattern.size() != mask.size()) {
			return Result<std::vector<uintptr_t>>::failure(-EINVAL);
		}
		std::vector<uintptr_t> hits;
		if (size < pattern.size()) {
			return Result<std::vector<uintptr_t>>::success(std::move(hits));
		}
		constexpr size_t CHUNK_SIZE = 64 * 1024;
		size_t overlap = pattern.size() - 1;
		std::vector<uint8_t> buf(CHUNK_SIZE + overlap);
		size_t offset = 0;

		while (offset < size) {
			size_t rem = size - offset;
			size_t to_read = rem < buf.size() ? rem : buf.size();
			auto got = read_bytes(start + offset, buf.data(), to_read);
			if (!got) {
				return Result<std::vector<uintptr_t>>::failure(got.err);
			}
			if (got.value < pattern.size()) {
				break;
			}
			size_t end = got.value - pattern.size() + 1;
			for (size_t i = 0; i < end; i++) {
				bool matched = true;
				for (size_t j = 0; j < pattern.size(); j++) {
					if ((buf[i + j] & mask[j]) != (pattern[j] & mask[j])) {
						matched = false;
						break;
					}
				}
				if (matched) {
					hits.push_back(start + offset + i);
				}
			}
			if (to_read < buf.size() || got.value <= overlap) {
				break;
			}
			offset += CHUNK_SIZE;
		}
		return Result<std::vector<uintptr_t>>::success(std::move(hits));
	}

private:
	Result<size_t> rw_call(uint32_t cmd, uintptr_t vaddr, void *buf, size_t len) const
	{
		if (!valid()) {
			return Result<size_t>::failure(-EBADF);
		}
		if (len == 0) {
			return Result<size_t>::success(0);
		}
		if (len > RWMEM_MAX_TRANSFER) {
			return Result<size_t>::failure(-EINVAL);
		}
		long ret = transport_->raw_call(cmd, static_cast<uintptr_t>(handle_),
					       vaddr, len,
					       reinterpret_cast<uintptr_t>(buf));
		if (ret < 0) {
			return Result<size_t>::failure(static_cast<int>(ret));
		}
		return Result<size_t>::success(static_cast<size_t>(ret));
	}

	Result<size_t> vector_call(Iovec *iovs, size_t count, VecMode mode) const
	{
		if (!valid()) {
			return Result<size_t>::failure(-EBADF);
		}
		if (count == 0) {
			return Result<size_t>::success(0);
		}
		long ret = transport_->raw_call(RWMEM_CMD_VECTOR,
					       static_cast<uintptr_t>(handle_),
					       reinterpret_cast<uintptr_t>(iovs),
					       count,
					       static_cast<uintptr_t>(mode));
		if (ret < 0) {
			return Result<size_t>::failure(static_cast<int>(ret));
		}
		return Result<size_t>::success(static_cast<size_t>(ret));
	}

	Result<unsigned long> iomap_call(uint32_t cmd, uintptr_t vaddr, void *buf,
					 size_t len, MemType mem_type) const
	{
		if (!valid()) {
			return Result<unsigned long>::failure(-EBADF);
		}
		if (len == 0 || len > RWMEM_IOMAP_MAX) {
			return Result<unsigned long>::failure(-EINVAL);
		}
		IomapArg arg{};
		arg.handle = handle_;
		arg.vaddr = vaddr;
		arg.pa = 0;
		arg.buf = reinterpret_cast<unsigned long>(buf);
		arg.size = len;
		arg.type = static_cast<int>(mem_type);
		long ret = transport_->raw_call(cmd, reinterpret_cast<uintptr_t>(&arg), 0, 0, 0);
		if (ret < 0) {
			return Result<unsigned long>::failure(static_cast<int>(ret));
		}
		return Result<unsigned long>::success(arg.pa);
	}

	const Transport *transport_ = nullptr;
	int handle_ = -1;
};

class Client {
public:
	Client() = default;
	explicit Client(std::unique_ptr<Transport> transport)
		: owned_(std::move(transport)), transport_(owned_.get())
	{
	}

	explicit Client(const Transport *transport)
		: owned_(nullptr), transport_(transport)
	{
	}

	static Result<Client> connect(const HandshakeConfig &cfg)
	{
		auto tr = SyscallTransport::connect(cfg);
		if (!tr) {
			return Result<Client>::failure(tr.err);
		}
		return Result<Client>::success(Client(std::move(tr.value)));
	}

	static Result<Client> connect(std::string key = "rwmem",
				      std::vector<long> slots = default_slots())
	{
		HandshakeConfig cfg;
		cfg.key = std::move(key);
		cfg.slots = std::move(slots);
		return connect(cfg);
	}

	static Result<Client> connect_sock(const SockConfig &cfg)
	{
		auto tr = SockTransport::connect(cfg);
		if (!tr) {
			return Result<Client>::failure(tr.err);
		}
		return Result<Client>::success(Client(std::move(tr.value)));
	}

	static Result<Client> connect_sock(std::string key = "rwmem")
	{
		SockConfig cfg;
		cfg.key = std::move(key);
		return connect_sock(cfg);
	}

	const Transport *transport() const { return transport_; }

	Result<Process> open(pid_t pid) const
	{
		if (!transport_ || pid <= 0) {
			return Result<Process>::failure(-EINVAL);
		}
		long ret = transport_->raw_call(RWMEM_CMD_OPEN,
					       static_cast<uintptr_t>(pid), 0, 0, 0);
		if (ret < 0) {
			return Result<Process>::failure(static_cast<int>(ret));
		}
		return Result<Process>::success(Process(transport_, static_cast<int>(ret)));
	}

	Result<std::vector<pid_t>> pid_list(size_t max_entries) const
	{
		if (!transport_) {
			return Result<std::vector<pid_t>>::failure(-EINVAL);
		}
		if (max_entries == 0) {
			return Result<std::vector<pid_t>>::success({});
		}
		std::vector<pid_t> buf(max_entries);
		long ret = transport_->raw_call(RWMEM_CMD_PID_LIST, 0,
					       reinterpret_cast<uintptr_t>(buf.data()),
					       max_entries, 0);
		if (ret < 0) {
			return Result<std::vector<pid_t>>::failure(static_cast<int>(ret));
		}
		size_t count = static_cast<size_t>(ret);
		if (count < buf.size()) {
			buf.resize(count);
		}
		return Result<std::vector<pid_t>>::success(std::move(buf));
	}

	Result<pid_t> find_pid(std::string_view name, pid_t start = 0) const
	{
		if (!transport_ || name.empty()) {
			return Result<pid_t>::failure(-EINVAL);
		}
		FindPidArg arg{};
		arg.start = start;
		size_t copy_len = name.size() < sizeof(arg.name) - 1 ? name.size() : sizeof(arg.name) - 1;
		std::memcpy(arg.name, name.data(), copy_len);
		long ret = transport_->raw_call(RWMEM_CMD_FIND_PID,
					       reinterpret_cast<uintptr_t>(&arg), 0, 0, 0);
		if (ret < 0) {
			return Result<pid_t>::failure(static_cast<int>(ret));
		}
		return Result<pid_t>::success(arg.pid);
	}

	Result<std::vector<pid_t>> find_all_pids(std::string_view name) const
	{
		std::vector<pid_t> out;
		pid_t start = 0;
		for (;;) {
			auto r = find_pid(name, start);
			if (!r) {
				if (r.err == -ENOENT) {
					break;
				}
				return Result<std::vector<pid_t>>::failure(r.err);
			}
			if (r.value <= start) {
				break;
			}
			out.push_back(r.value);
			start = r.value;
		}
		return Result<std::vector<pid_t>>::success(std::move(out));
	}

	Status touch(TouchCmd cmd, int x, int y, int slot = 0) const
	{
		if (!transport_) {
			return Status{-EINVAL};
		}
		TouchArg arg{};
		arg.cmd = static_cast<int>(cmd);
		arg.x = x;
		arg.y = y;
		arg.slot = slot;
		long ret = transport_->raw_call(RWMEM_CMD_TOUCH,
					       reinterpret_cast<uintptr_t>(&arg), 0, 0, 0);
		return Status{ret < 0 ? static_cast<int>(ret) : 0};
	}

	Result<TouchInfo> touch_info() const
	{
		if (!transport_) {
			return Result<TouchInfo>::failure(-EINVAL);
		}
		TouchArg arg{};
		arg.cmd = static_cast<int>(TouchCmd::Info);
		long ret = transport_->raw_call(RWMEM_CMD_TOUCH,
					       reinterpret_cast<uintptr_t>(&arg), 0, 0, 0);
		if (ret < 0) {
			return Result<TouchInfo>::failure(static_cast<int>(ret));
		}
		return Result<TouchInfo>::success(TouchInfo{arg.x, arg.y, arg.slot});
	}

	Status touch_block(bool block) const
	{
		return touch(TouchCmd::Block, block ? 1 : 0, 0, 0);
	}

	Status tap(int x, int y, unsigned int hold_ms = 50, int slot = -1) const
	{
		Status st = touch(TouchCmd::Down, x, y, slot);
		if (!st) {
			return st;
		}
		if (hold_ms > 0) {
			::usleep(hold_ms * 1000U);
		}
		return touch(TouchCmd::Up, x, y, slot);
	}

	Status swipe(const SwipeSpec &spec) const
	{
		unsigned int steps = spec.steps ? spec.steps : 1;
		unsigned int step_us = (spec.duration_ms * 1000U) / steps;
		long long dx = static_cast<long long>(spec.to_x) - spec.from_x;
		long long dy = static_cast<long long>(spec.to_y) - spec.from_y;

		Status st = touch(TouchCmd::Down, spec.from_x, spec.from_y, spec.slot);
		if (!st) {
			return st;
		}
		for (unsigned int i = 1; i <= steps; i++) {
			if (step_us > 0) {
				::usleep(step_us);
			}
			int x = static_cast<int>(spec.from_x + (dx * i) / steps);
			int y = static_cast<int>(spec.from_y + (dy * i) / steps);
			st = touch(TouchCmd::Move, x, y, spec.slot);
			if (!st) {
				touch(TouchCmd::Up, x, y, spec.slot);
				return st;
			}
		}
		return touch(TouchCmd::Up, spec.to_x, spec.to_y, spec.slot);
	}

	class TouchBlockGuard {
	public:
		TouchBlockGuard() = default;
		explicit TouchBlockGuard(const Client *client)
			: client_(client), active_(client != nullptr)
		{
		}
		TouchBlockGuard(const TouchBlockGuard &) = delete;
		TouchBlockGuard &operator=(const TouchBlockGuard &) = delete;
		TouchBlockGuard(TouchBlockGuard &&other) noexcept
			: client_(other.client_), active_(other.active_)
		{
			other.client_ = nullptr;
			other.active_ = false;
		}
		~TouchBlockGuard() { release(); }

		Status release()
		{
			if (!active_ || !client_) {
				return Status{0};
			}
			active_ = false;
			return client_->touch_block(false);
		}

	private:
		const Client *client_ = nullptr;
		bool active_ = false;
	};

	Result<TouchBlockGuard> touch_block_guard() const
	{
		Status st = touch_block(true);
		if (!st) {
			return Result<TouchBlockGuard>::failure(st.err);
		}
		return Result<TouchBlockGuard>::success(TouchBlockGuard(this));
	}

private:
	std::unique_ptr<Transport> owned_;
	const Transport *transport_ = nullptr;
};

} // namespace rwmem

#endif

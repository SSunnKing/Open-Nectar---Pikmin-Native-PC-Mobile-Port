/**
 * @file pc_log_file.h
 * @brief Archivo de log con tamaño máximo (pikmin.log, pikmin2.log en Android).
 *
 * Al llegar al límite conserva el final, que es lo que el launcher añade al
 * informe de crash. No reserva memoria: tras una caída, el hilo que escribe
 * tiene que poder seguir aunque otro muriera con el cerrojo de malloc tomado.
 */
#pragma once

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <fcntl.h>
#include <sys/types.h>
#include <unistd.h>

class PcLogFile {
public:
	static constexpr off_t kDefaultLimit = 512 * 1024;

	/** Vacía el archivo y empieza a escribir en él. Una vez por proceso. */
	bool open(const char* path, off_t limit = kDefaultLimit)
	{
		const int fd = ::open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
		if (fd < 0) return false;
		mLimit = limit;
		mFd.store(fd, std::memory_order_release);
		return true;
	}

	/** Solo desde un hilo. Antes de open() no hace nada. */
	void write(const char* data, size_t size)
	{
		const int fd = mFd.load(std::memory_order_acquire);
		if (fd < 0) return;
		if (mSize + static_cast<off_t>(size) > mLimit && !keepTail(fd)) return;
		writeAt(fd, data, size, mSize);
	}

private:
	bool writeAt(int fd, const char* data, size_t size, off_t& at)
	{
		while (size > 0) {
			const ssize_t n = pwrite(fd, data, size, at);
			if (n < 0 && errno == EINTR) continue;
			if (n <= 0) return false;
			data += n;
			size -= static_cast<size_t>(n);
			at += n;
		}
		return true;
	}

	// Copia el último cuarto al principio y corta. El final original queda
	// intacto hasta el corte: una caída a mitad no pierde las últimas líneas.
	bool keepTail(int fd)
	{
		const off_t keep = mLimit / 4;
		off_t from       = mSize > keep ? mSize - keep : 0;
		off_t to         = 0;
		while (from < mSize) {
			const ssize_t n = pread(fd, mCopy, sizeof mCopy, from);
			if (n < 0 && errno == EINTR) continue;
			if (n <= 0 || !writeAt(fd, mCopy, static_cast<size_t>(n), to)) return false;
			from += n;
		}
		if (ftruncate(fd, to) != 0) return false;
		mSize = to;
		return true;
	}

	std::atomic<int> mFd { -1 };
	off_t mLimit = kDefaultLimit;
	off_t mSize  = 0;
	char mCopy[4096];
};

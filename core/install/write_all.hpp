#pragma once
#include <unistd.h>

#include <cerrno>
#include <cstddef>

namespace rb {

// How many bytes were written: fewer after an error, which is in errno.
inline size_t write_all(int file, const char* data, size_t size) {
    size_t done = 0;
    while (done < size) {
        const ssize_t written = write(file, data + done, size - done);
        if (written > 0) {
            done += static_cast<size_t>(written);
        } else if (written == 0 || errno != EINTR) {
            if (written == 0) errno = ENOSPC;
            break;
        }
    }
    return done;
}

}  // namespace rb

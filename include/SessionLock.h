#pragma once
#include <filesystem>
#include <stdexcept>
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>

using namespace std;

// Один процесс владеет каталогом данных до завершения сеанса.
class SessionLock {
    int descriptor = -1;

public:
    explicit SessionLock(const filesystem::path& folder) {
        filesystem::create_directories(folder);
        descriptor = open((folder / ".session.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (descriptor < 0) throw runtime_error("Каталог данных недоступен.");
        if (flock(descriptor, LOCK_EX | LOCK_NB) != 0) {
            close(descriptor);
            descriptor = -1;
            throw runtime_error("Эта база уже открыта в другом окне. Закройте предыдущий сеанс.");
        }
    }

    ~SessionLock() {
        if (descriptor >= 0) {
            flock(descriptor, LOCK_UN);
            close(descriptor);
        }
    }

    SessionLock(const SessionLock&) = delete;
    SessionLock& operator=(const SessionLock&) = delete;
};

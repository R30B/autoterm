#pragma once

#include <string>
#include <mutex>
#include <ctime>
#include <cstdint>
#include <memory>

namespace autoterm {

class TranscriptLogger {
public:
    TranscriptLogger(const std::string& sessionName, const std::string& logsDir = ".", uint16_t cols = 80, uint16_t rows = 24);
    ~TranscriptLogger();

    TranscriptLogger(const TranscriptLogger&) = delete;
    TranscriptLogger& operator=(const TranscriptLogger&) = delete;

    void log(const std::string& data);
    void resize(uint16_t cols, uint16_t rows);
    void flush();
    const std::string& getFilePath() const { return filePath_; }

    static std::string generateLogFileName(const std::string& sessionName, std::time_t timeVal = 0);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::string filePath_;
    std::mutex mutex_;
};

} // namespace autoterm

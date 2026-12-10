#include "autoterm/transcript.h"
#include "autoterm/ansi.h"
#include <vterm.h>
#include <algorithm>
#include <filesystem>
#include <iomanip>
#include <regex>
#include <sstream>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace autoterm {

namespace {

void encodeUtf8(uint32_t cp, std::string& out) {
    if (cp == 0) return;
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::string sanitizeTranscriptLine(const std::string& raw, bool* wasSentinelOnly) {
    if (wasSentinelOnly) *wasSentinelOnly = false;
    if (raw.empty()) return "";

    static const std::regex sentinelSuffixPattern(
        R"(;\s*(?:__at_end|\[Console\]::Write\([^\)]*\)|printf\s+"[^\"]*"\s*\$\?)|(?:\s*&\s*echo\s+__AUTOTERM_END_[^_\r\n]+_[^_\r\n]*__)|(?:__AUTOTERM_END_[^_\r\n]+_[^_\r\n]*__)|(?:\](?:133|633);[A-Za-z0-9;\$\(\)\{\}\?\s\=!\"]*))"
    );
    std::string cleaned = std::regex_replace(raw, sentinelSuffixPattern, "");
    while (!cleaned.empty() && (cleaned.back() == ' ' || cleaned.back() == '\t')) {
        cleaned.pop_back();
    }
    if (wasSentinelOnly && cleaned.empty()) {
        *wasSentinelOnly = true;
    }
    return cleaned;
}

template <typename CellFn>
std::string extractCellsString(int cols, CellFn&& getCell, bool trimTrailingSpaces) {
    std::string out;
    out.reserve(static_cast<size_t>(std::max(0, cols)));
    int pendingSpaces = 0;
    for (int col = 0; col < cols; ++col) {
        VTermScreenCell cell{};
        if (!getCell(col, &cell)) {
            break;
        }
        if (cell.chars[0] == static_cast<uint32_t>(-1)) {
            continue;
        }
        if (cell.chars[0] == 0) {
            ++pendingSpaces;
            continue;
        }
        if (pendingSpaces > 0) {
            out.append(static_cast<size_t>(pendingSpaces), ' ');
            pendingSpaces = 0;
        }
        for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && cell.chars[i] != 0; ++i) {
            encodeUtf8(cell.chars[i], out);
        }
    }
    if (trimTrailingSpaces) {
        while (!out.empty() && (out.back() == ' ' || out.back() == '\t')) {
            out.pop_back();
        }
    }
    return out;
}

} // namespace

struct TranscriptLogger::Impl {
    VTerm* vt = nullptr;
    VTermState* state = nullptr;
    VTermScreen* screen = nullptr;
    VTermScreenCallbacks callbacks{};
    int cols = 80;
    int rows = 24;
    int committedRow = 0;
    int highWaterRow = 0;
    int savedCommittedRow = 0;
    int savedHighWaterRow = 0;
    bool inAltScreen = false;
    bool suppressCallbacks = false;
    std::vector<bool> dirtyRows;

    uint64_t activeLineOffset = 0;
    uint64_t physicalFileSize = 0;

#ifdef _WIN32
    HANDLE fileHandle = INVALID_HANDLE_VALUE;
#else
    int fileFd = -1;
#endif

    Impl(const std::string& filePath, uint16_t initCols, uint16_t initRows)
        : cols(std::max<int>(1, initCols)),
          rows(std::max<int>(1, initRows)),
          dirtyRows(static_cast<size_t>(rows), false) {
        openFile(filePath);

        vt = vterm_new(rows, cols);
        vterm_set_utf8(vt, 1);
        state = vterm_obtain_state(vt);
        screen = vterm_obtain_screen(vt);
        vterm_screen_enable_altscreen(screen, 1);
        vterm_screen_enable_reflow(screen, false);

        callbacks = {};
        callbacks.damage = &Impl::onDamage;
        callbacks.moverect = &Impl::onMoveRect;
        callbacks.movecursor = &Impl::onMoveCursor;
        callbacks.settermprop = &Impl::onSetTermProp;
        callbacks.resize = &Impl::onResize;
        callbacks.sb_pushline = &Impl::onSbPushLine;
        callbacks.sb_clear = &Impl::onSbClear;
        vterm_screen_set_callbacks(screen, &callbacks, this);

        suppressCallbacks = true;
        vterm_screen_reset(screen, 1);
        static const char kEnableLnm[] = "\x1b[20h";
        vterm_input_write(vt, kEnableLnm, sizeof(kEnableLnm) - 1);
        suppressCallbacks = false;
    }

    ~Impl() {
        if (vt) {
            vterm_free(vt);
            vt = nullptr;
        }
        closeFile();
    }

    void openFile(const std::string& filePath) {
#ifdef _WIN32
        fileHandle = CreateFileA(
            filePath.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL,
            nullptr
        );
        if (fileHandle != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER sz{};
            if (GetFileSizeEx(fileHandle, &sz) && sz.QuadPart > 0) {
                activeLineOffset = static_cast<uint64_t>(sz.QuadPart);
                physicalFileSize = activeLineOffset;
            }
        }
#else
        fileFd = ::open(filePath.c_str(), O_RDWR | O_CREAT, 0644);
        if (fileFd >= 0) {
            off_t endPos = ::lseek(fileFd, 0, SEEK_END);
            if (endPos > 0) {
                activeLineOffset = static_cast<uint64_t>(endPos);
                physicalFileSize = activeLineOffset;
            }
        }
#endif
    }

    void closeFile() {
#ifdef _WIN32
        if (fileHandle != INVALID_HANDLE_VALUE) {
            CloseHandle(fileHandle);
            fileHandle = INVALID_HANDLE_VALUE;
        }
#else
        if (fileFd >= 0) {
            ::close(fileFd);
            fileFd = -1;
        }
#endif
    }

    bool isFileOpen() const {
#ifdef _WIN32
        return fileHandle != INVALID_HANDLE_VALUE;
#else
        return fileFd >= 0;
#endif
    }

    void writeAt(uint64_t offset, const char* data, size_t len) {
        if (!isFileOpen() || len == 0) return;
#ifdef _WIN32
        LARGE_INTEGER pos{};
        pos.QuadPart = static_cast<LONGLONG>(offset);
        if (!SetFilePointerEx(fileHandle, pos, nullptr, FILE_BEGIN)) return;
        size_t total = 0;
        while (total < len) {
            DWORD chunk = static_cast<DWORD>(std::min<size_t>(len - total, 0x7FFFFFFF));
            DWORD written = 0;
            if (!WriteFile(fileHandle, data + total, chunk, &written, nullptr) || written == 0) {
                break;
            }
            total += written;
        }
        uint64_t endOffset = offset + total;
        if (endOffset > physicalFileSize) {
            physicalFileSize = endOffset;
        }
#else
        if (::lseek(fileFd, static_cast<off_t>(offset), SEEK_SET) < 0) return;
        size_t total = 0;
        while (total < len) {
            ssize_t written = ::write(fileFd, data + total, len - total);
            if (written < 0) {
                if (errno == EINTR) continue;
                break;
            }
            total += static_cast<size_t>(written);
        }
        uint64_t endOffset = offset + total;
        if (endOffset > physicalFileSize) {
            physicalFileSize = endOffset;
        }
#endif
    }

    void truncateAt(uint64_t newSize) {
        if (!isFileOpen()) return;
#ifdef _WIN32
        LARGE_INTEGER pos{};
        pos.QuadPart = static_cast<LONGLONG>(newSize);
        if (SetFilePointerEx(fileHandle, pos, nullptr, FILE_BEGIN)) {
            if (SetEndOfFile(fileHandle)) {
                physicalFileSize = newSize;
            }
        }
#else
        while (::ftruncate(fileFd, static_cast<off_t>(newSize)) != 0) {
            if (errno != EINTR) return;
        }
        physicalFileSize = newSize;
#endif
    }

    void flushDiskBuffers() {
#ifdef _WIN32
        if (fileHandle != INVALID_HANDLE_VALUE) {
            FlushFileBuffers(fileHandle);
        }
#endif
    }

    bool isContinuationRow(int row) const {
        if (!state || row <= 0 || row >= rows) return false;
        const VTermLineInfo* info = vterm_state_get_lineinfo(state, row);
        return info && info->continuation != 0;
    }

    void emitPermanentLine(const std::string& raw) {
        if (!isFileOpen()) return;
        bool wasSentinelOnly = false;
        std::string cleaned = sanitizeTranscriptLine(raw, &wasSentinelOnly);
        if (wasSentinelOnly) {
            return;
        }
        cleaned.push_back('\n');
        writeAt(activeLineOffset, cleaned.data(), cleaned.size());
        activeLineOffset += cleaned.size();
    }

    std::string extractScreenRow(int row, bool trimTrailingSpaces) const {
        return extractCellsString(cols, [&](int col, VTermScreenCell* cell) {
            VTermPos pos{};
            pos.row = row;
            pos.col = col;
            return vterm_screen_get_cell(screen, pos, cell) != 0;
        }, trimTrailingSpaces);
    }

    std::string extractLogicalRowGroup(int startRow, int maxRowInclusive, int* nextRowOut, bool* anyDirtyOut) const {
        int lastRow = startRow;
        while (lastRow < maxRowInclusive && isContinuationRow(lastRow + 1)) {
            ++lastRow;
        }
        bool dirty = false;
        std::string combined;
        for (int r = startRow; r <= lastRow; ++r) {
            if (r >= 0 && r < static_cast<int>(dirtyRows.size()) && dirtyRows[static_cast<size_t>(r)]) {
                dirty = true;
            }
            combined += extractScreenRow(r, r == lastRow);
        }
        if (nextRowOut) *nextRowOut = lastRow + 1;
        if (anyDirtyOut) *anyDirtyOut = dirty;
        return combined;
    }

    void commitRange(int startRow, int endRowExclusive) {
        if (inAltScreen) return;
        int r = std::max(0, startRow);
        int limit = std::min(rows, endRowExclusive);
        while (r < limit) {
            int nextR = r + 1;
            bool anyDirty = false;
            std::string logical = extractLogicalRowGroup(r, limit - 1, &nextR, &anyDirty);
            for (int k = r; k < nextR; ++k) {
                dirtyRows[static_cast<size_t>(k)] = false;
            }
            bool alreadyCommittedClean = (r < highWaterRow && !anyDirty);
            if (!alreadyCommittedClean) {
                emitPermanentLine(logical);
            }
            if (nextR > highWaterRow) {
                highWaterRow = nextR;
            }
            r = nextR;
        }
    }

    void commitHardLinesBeforeCursor() {
        if (inAltScreen || !state) return;
        VTermPos cursor{};
        vterm_state_get_cursorpos(state, &cursor);
        int hardLimit = cursor.row;
        while (hardLimit > committedRow && isContinuationRow(hardLimit)) {
            --hardLimit;
        }
        if (hardLimit > committedRow) {
            commitRange(committedRow, hardLimit);
            committedRow = hardLimit;
        }
    }

    void syncTrailingPreview() {
        if (inAltScreen || !state) return;
        commitHardLinesBeforeCursor();
        VTermPos cursor{};
        vterm_state_get_cursorpos(state, &cursor);

        std::string preview;
        if (cursor.row >= committedRow && cursor.row < rows) {
            int nextR = committedRow;
            bool anyDirty = false;
            std::string logical = extractLogicalRowGroup(committedRow, cursor.row, &nextR, &anyDirty);
            bool alreadyCommittedClean = (committedRow < highWaterRow && !anyDirty);
            if (!alreadyCommittedClean && !logical.empty()) {
                bool wasSentinelOnly = false;
                std::string cleaned = sanitizeTranscriptLine(logical, &wasSentinelOnly);
                if (!wasSentinelOnly) {
                    preview = std::move(cleaned);
                }
            }
        }

        if (!preview.empty()) {
            writeAt(activeLineOffset, preview.data(), preview.size());
        }
        uint64_t desiredSize = activeLineOffset + preview.size();
        if (physicalFileSize != desiredSize) {
            truncateAt(desiredSize);
        }
    }

    static int onDamage(VTermRect rect, void* user) {
        auto* impl = static_cast<Impl*>(user);
        if (!impl || impl->suppressCallbacks || impl->inAltScreen) {
            return 1;
        }
        int r0 = std::max(0, rect.start_row);
        int r1 = std::min(rect.end_row, static_cast<int>(impl->dirtyRows.size()));
        for (int r = r0; r < r1; ++r) {
            impl->dirtyRows[static_cast<size_t>(r)] = true;
        }
        return 1;
    }

    static int onMoveRect(VTermRect dest, VTermRect src, void* user) {
        auto* impl = static_cast<Impl*>(user);
        if (!impl || impl->suppressCallbacks || impl->inAltScreen) {
            return 0;
        }
        int downward = src.start_row - dest.start_row;
        int startRow = std::max(0, dest.start_row);
        int endRow = std::min(impl->rows, dest.end_row);
        if (downward > 0 && startRow < endRow) {
            for (int r = startRow; r < endRow; ++r) {
                int srcR = r + downward;
                impl->dirtyRows[static_cast<size_t>(r)] =
                    (srcR >= 0 && srcR < impl->rows) ? impl->dirtyRows[static_cast<size_t>(srcR)] : false;
            }
            for (int r = endRow; r < std::min(impl->rows, src.end_row); ++r) {
                impl->dirtyRows[static_cast<size_t>(r)] = false;
            }
        } else if (downward < 0 && startRow < endRow) {
            for (int r = endRow - 1; r >= startRow; --r) {
                int srcR = r + downward;
                impl->dirtyRows[static_cast<size_t>(r)] =
                    (srcR >= 0 && srcR < impl->rows) ? impl->dirtyRows[static_cast<size_t>(srcR)] : false;
            }
        }
        impl->commitHardLinesBeforeCursor();
        return 1;
    }

    static int onMoveCursor(VTermPos pos, VTermPos /*oldpos*/, int /*visible*/, void* user) {
        auto* impl = static_cast<Impl*>(user);
        if (!impl || impl->suppressCallbacks || impl->inAltScreen) {
            return 1;
        }
        if (impl->isContinuationRow(pos.row)) {
            return 1;
        }
        if (pos.row > impl->committedRow) {
            impl->commitRange(impl->committedRow, pos.row);
            impl->committedRow = pos.row;
        } else if (pos.row < impl->committedRow) {
            impl->committedRow = pos.row;
            while (impl->committedRow > 0 && impl->isContinuationRow(impl->committedRow)) {
                --impl->committedRow;
            }
        }
        return 1;
    }

    static int onSetTermProp(VTermProp prop, VTermValue* val, void* user) {
        auto* impl = static_cast<Impl*>(user);
        if (!impl || impl->suppressCallbacks || !val) {
            return 1;
        }
        if (prop == VTERM_PROP_ALTSCREEN) {
            bool entering = (val->boolean != 0);
            if (entering && !impl->inAltScreen) {
                impl->syncTrailingPreview();
                impl->savedCommittedRow = impl->committedRow;
                impl->savedHighWaterRow = impl->highWaterRow;
                impl->inAltScreen = true;
            } else if (!entering && impl->inAltScreen) {
                impl->inAltScreen = false;
                impl->committedRow = std::min(impl->savedCommittedRow, impl->rows);
                impl->highWaterRow = std::min(impl->savedHighWaterRow, impl->rows);
            }
        }
        return 1;
    }

    static int onResize(int newRows, int newCols, void* user) {
        auto* impl = static_cast<Impl*>(user);
        if (!impl) return 1;
        impl->rows = std::max(1, newRows);
        impl->cols = std::max(1, newCols);
        std::vector<bool> nextDirty(static_cast<size_t>(impl->rows), false);
        size_t copyCount = std::min(nextDirty.size(), impl->dirtyRows.size());
        for (size_t i = 0; i < copyCount; ++i) {
            nextDirty[i] = impl->dirtyRows[i];
        }
        impl->dirtyRows = std::move(nextDirty);
        if (impl->committedRow > impl->rows) impl->committedRow = impl->rows;
        if (impl->highWaterRow > impl->rows) impl->highWaterRow = impl->rows;
        if (impl->state) {
            VTermPos cursor{};
            vterm_state_get_cursorpos(impl->state, &cursor);
            if (impl->committedRow > cursor.row) impl->committedRow = cursor.row;
        }
        return 1;
    }

    static int onSbPushLine(int pushCols, const VTermScreenCell* cells, void* user) {
        auto* impl = static_cast<Impl*>(user);
        if (!impl) return 1;
        if (impl->suppressCallbacks || impl->inAltScreen) {
            if (impl->committedRow > 0) --impl->committedRow;
            if (impl->highWaterRow > 0) --impl->highWaterRow;
            return 1;
        }
        if (impl->committedRow > 0) {
            --impl->committedRow;
            if (impl->highWaterRow > 0) --impl->highWaterRow;
            return 1;
        }
        std::string line = extractCellsString(pushCols, [&](int col, VTermScreenCell* cell) {
            *cell = cells[col];
            return true;
        }, true);
        impl->emitPermanentLine(line);
        if (impl->highWaterRow > 0) --impl->highWaterRow;
        return 1;
    }

    static int onSbClear(void* /*user*/) {
        return 1;
    }
};

std::string TranscriptLogger::generateLogFileName(const std::string& sessionName, std::time_t timeVal) {
    if (timeVal == 0) {
        timeVal = std::time(nullptr);
    }
    struct tm tmBuf;
#ifdef _WIN32
    localtime_s(&tmBuf, &timeVal);
#else
    localtime_r(&timeVal, &tmBuf);
#endif
    std::stringstream ss;
    ss << sessionName << "_"
       << std::setfill('0') << std::setw(2) << tmBuf.tm_mday
       << std::setfill('0') << std::setw(2) << (tmBuf.tm_mon + 1)
       << std::setfill('0') << std::setw(4) << (tmBuf.tm_year + 1900)
       << "_"
       << std::setfill('0') << std::setw(2) << tmBuf.tm_hour
       << std::setfill('0') << std::setw(2) << tmBuf.tm_min
       << std::setfill('0') << std::setw(2) << tmBuf.tm_sec
       << ".log";
    return ss.str();
}

TranscriptLogger::TranscriptLogger(const std::string& sessionName, const std::string& logsDir, uint16_t cols, uint16_t rows) {
    std::string filename = generateLogFileName(sessionName);
    if (!logsDir.empty()) {
        std::filesystem::path p(logsDir);
        std::error_code ec;
        std::filesystem::create_directories(p, ec);
        filePath_ = (p / filename).string();
    } else {
        filePath_ = filename;
    }

    impl_ = std::make_unique<Impl>(filePath_, cols, rows);
}

TranscriptLogger::~TranscriptLogger() {
    flush();
    impl_.reset();
}

void TranscriptLogger::log(const std::string& data) {
    if (data.empty()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!impl_ || !impl_->vt) return;
    vterm_input_write(impl_->vt, data.data(), data.size());
    impl_->syncTrailingPreview();
}

void TranscriptLogger::resize(uint16_t cols, uint16_t rows) {
    if (cols == 0 || rows == 0) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!impl_ || !impl_->vt) return;
    if (static_cast<int>(cols) == impl_->cols && static_cast<int>(rows) == impl_->rows) {
        return;
    }
    impl_->syncTrailingPreview();
    vterm_set_size(impl_->vt, static_cast<int>(rows), static_cast<int>(cols));
}

void TranscriptLogger::flush() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (impl_ && impl_->vt) {
        impl_->syncTrailingPreview();
        impl_->flushDiskBuffers();
    }
}

} // namespace autoterm

#include "file_source.hpp"
#include "device.hpp"
#include <cstring>
#include <string>
#include <algorithm>

FileSource::FileSource(const std::string& path, 
                       std::uint32_t size, 
                       std::uint32_t cache_size,
                       bool wrap,
                       bool auto_increment)
    : CachedSource(this, &FileSource::fetch, &FileSource::store, size, cache_size, wrap, auto_increment)
{
    FRESULT fr;
    FILINFO finfo;

    fr = f_stat(path.c_str(), &finfo);
    
    if (fr == FR_NO_FILE) {
        fr = f_open(&file_, path.c_str(), FA_CREATE_ALWAYS | FA_READ | FA_WRITE);
        if (fr != FR_OK) return;
        valid_ = true;
        if (storage_size_ > 0) grow_or_cut(path, storage_size_);
    } else if (fr == FR_OK) {
        fr = f_open(&file_, path.c_str(), FA_READ | FA_WRITE);
        if (fr == FR_DENIED || fr == FR_WRITE_PROTECTED) {
            // Read-only file attribute or write-protected medium:
            // fall back to a read-only mount instead of failing
            fr = f_open(&file_, path.c_str(), FA_READ);
            if (fr == FR_OK) read_only_ = true;
        }
        // No blink() here: a runtime mount runs under EXWAIT and a blocking
        // LED pattern would hold the Z80 in /WAIT long enough to risk DRAM
        // decay. The caller sees the failure via valid().
        if (fr != FR_OK) return;
        valid_ = true;

        std::uint32_t fileSize = f_size(&file_);
        if (read_only_) {
            storage_size_ = fileSize; // never resize a read-only file
        } else if (storage_size_ == 0) {
            storage_size_ = fileSize;
        } else if (storage_size_ != fileSize) {
            grow_or_cut(path, storage_size_);
        }
    }

    pos_ = 0;
}

FileSource::~FileSource() {
    flush();
    if (valid_) f_close(&file_);
}

int FileSource::flush() {
    int ret = CachedSource::flush();
    // Push FatFS's dirty sector buffer and directory entry to the medium;
    // without this the tail of a write sits in RAM until the file is closed.
    if (valid_ && !read_only_ && f_sync(&file_) != FR_OK) ret = -1;
    return ret;
}

int FileSource::resize(std::uint32_t new_size) {
    if (!valid_ || read_only_) return -1;
    if (CachedSource::flush() != 0) return -1;
    // The cache may cover a region past the new end; drop it entirely
    cache_start_ = 0;
    cache_valid_ = 0;
    cache_dirty_ = false;

    std::uint32_t current = f_size(&file_);
    if (new_size > current) {
        // Fast expansion: allocate clusters WITHOUT writing fill data
        // (f_lseek past EOF in write mode expands the file; the grown
        // region's content is undefined). resize() callers - the FDC
        // formatter - overwrite the whole grown area, and zero-filling
        // it first through FatFS doubled every page program on flash.
        // File creation (resize_file in the constructor) still zero-fills.
        if (f_lseek(&file_, new_size) != FR_OK) return -1;
    } else if (new_size < current) {
        if (f_lseek(&file_, new_size) != FR_OK) return -1;
        if (f_truncate(&file_) != FR_OK) return -1;
    }
    if (f_size(&file_) != new_size) return -1;
    // No f_sync here: the caller's flush() makes the result durable, and
    // an extra sync per call meant an extra flash map cycle per track.
    storage_size_ = new_size;
    if (pos_ > new_size) pos_ = new_size;
    return 0;
}

// Kept free on flash:/ when an image is created or grown: saving a setting
// writes a second copy of the ini there first (setup_page_ramdisks.cpp
// keeps the same reserve)
static constexpr std::uint32_t FLASH_RESERVE = 16 * 1024;

// Is there room to grow an image by `bytes`? Asked before anything is
// written: filling the volume up to find out would leave it full - or, with
// the piece removed again, wear the flash at every start of the card.
static bool __attribute__((noinline)) has_room(const std::string& path, std::uint32_t bytes) {
    char vol[8] = "";
    const std::size_t colon = path.find(':');
    if (colon == std::string::npos || colon + 2 > sizeof(vol)) return true;
    path.copy(vol, colon + 1);
    vol[colon + 1] = 0;
    DWORD clusters = 0;
    FATFS* fs = nullptr;
    if (f_getfree(vol, &clusters, &fs) != FR_OK || !fs) return true;   // the write itself will tell
    const std::uint64_t room = static_cast<std::uint64_t>(clusters) * fs->csize * 512u;
    return room >= static_cast<std::uint64_t>(bytes) + (path.compare(0, 5, "flash") ? 0u : FLASH_RESERVE);
}

// The constructor's resize: a file that cannot get its size keeps the one
// it had, and the source serves that much (0 = nothing: the device that
// asked is skipped or its accesses fail, as with an empty image)
void FileSource::grow_or_cut(const std::string& path, std::uint32_t new_size) {
    const std::uint32_t old_size = f_size(&file_);
    if (new_size <= old_size || has_room(path, new_size - old_size)) resize_file(new_size);
    if (f_size(&file_) != new_size) storage_size_ = f_size(&file_);
}

void FileSource::resize_file(std::uint32_t new_size) {
    FRESULT fr;

    std::uint32_t current_size = f_size(&file_);
    if (new_size < current_size) {
        // truncate
        fr = f_lseek(&file_, new_size);
        if (fr != FR_OK) {
            return;
        }
        fr = f_truncate(&file_);
        if (fr != FR_OK) {
            return;
        }
        f_sync(&file_);
    } else if (new_size > current_size) {
        // expand with zeros
        f_lseek(&file_, current_size);
        std::vector<std::uint8_t> zeros(128, 0);
        std::uint32_t remaining = new_size - current_size;
        while (remaining > 0) {
            UINT bw = 0;
            std::uint32_t chunk = (remaining > zeros.size()) ? zeros.size() : remaining;
            f_write(&file_, zeros.data(), chunk, &bw);
            if (bw != chunk) {
                // Medium full/error: the caller sees the short size. What was
                // written goes again - a partial image is no use and would
                // leave the volume full, with no room to save a setting
                if (f_lseek(&file_, current_size) == FR_OK) f_truncate(&file_);
                f_sync(&file_);
                return;
            }
            remaining -= bw;
        }
        f_sync(&file_);
    }
}

int FileSource::fetch(void *ctx, std::uint32_t index, std::uint8_t* buf,
                          std::uint32_t size, std::uint32_t &read)
{
    FileSource* self = static_cast<FileSource*>(ctx);
    read = 0;
    if (self->storage_size_ == 0) return 0;

    if (self->wrap_)
        index %= self->storage_size_;
    else if (index >= self->storage_size_)
        return 0;

    std::uint32_t remain = self->storage_size_ - index;
    std::uint32_t first_len = (size < remain) ? size : remain;

    f_lseek(&self->file_, index);
    UINT br;
    FRESULT fr = f_read(&self->file_, buf, first_len, &br);
    if (fr != FR_OK) return -1;
    read = br;

    // Wrap if enabled
    if (self->wrap_ && read == first_len && read < size) {
        std::uint32_t second_len = size - read;
        if (second_len > self->storage_size_) second_len = self->storage_size_;
        f_lseek(&self->file_, 0);
        UINT br2;
        fr = f_read(&self->file_, buf + read, second_len, &br2);
        if (fr != FR_OK) return -1;
        read += br2;
    }

    return 0;
}

int FileSource::store(void *ctx, std::uint32_t index, const std::uint8_t* buf,
                           std::uint32_t size, std::uint32_t &written)
{
    FileSource* self = static_cast<FileSource*>(ctx);
    written = 0;
    if (self->read_only_) return -1;
    if (self->storage_size_ == 0) return -1;

    if (self->wrap_)
        index %= self->storage_size_;
    else if (index >= self->storage_size_)
        return 0;

    std::uint32_t remain = self->storage_size_ - index;
    std::uint32_t first_len = (size < remain) ? size : remain;

    f_lseek(&self->file_, index);
    UINT bw;
    FRESULT fr = f_write(&self->file_, buf, first_len, &bw);
    if (fr != FR_OK) return -1;
    written = bw;

    // Wrap if enabled
    if (self->wrap_ && written == first_len && written < size) {
        std::uint32_t second_len = size - written;
        if (second_len > self->storage_size_) second_len = self->storage_size_;
        f_lseek(&self->file_, 0);
        UINT bw2;
        fr = f_write(&self->file_, buf + written, second_len, &bw2);
        if (fr != FR_OK) return -1;
        written += bw2;
    }

    return 0;
}

#include "platform/asset_pak.h"

#include "platform/path.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <fcntl.h>
#include <sys/types.h>
#include <unistd.h>

namespace {

const char kMagic[4] = { 'M', 'C', 'P', 'K' };
const std::uint32_t kVersion = 1;
const std::size_t kHeaderBytes = 32;
const std::size_t kEntryBytes = 16;
const std::uint32_t kMaxEntries = 100000;
const std::uint32_t kMaxNamesBytes = 16u * 1024u * 1024u;
const char kArchiveName[] = "assets.pak";

struct Entry {
    std::uint32_t hash;
    std::uint32_t nameOffset;
    std::uint32_t dataOffset;
    std::uint32_t size;
};

struct State {
    State() : open(false) {}
    bool open;
    std::string archivePath;
    std::vector<Entry> entries;
    std::vector<char> names;
};

State& state() {
    static State s;
    return s;
}

std::uint32_t readU32(const unsigned char* p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) |
           static_cast<std::uint32_t>(p[3]);
}

char lowerAscii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string asciiLower(const std::string& in) {
    std::string out = in;
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = lowerAscii(out[i]);
    return out;
}

bool startsWithIgnoreCase(const std::string& text, const std::string& prefix) {
    if (prefix.size() > text.size()) return false;
    for (std::size_t i = 0; i < prefix.size(); ++i)
        if (lowerAscii(text[i]) != lowerAscii(prefix[i]))
            return false;
    return true;
}

bool equalsIgnoreCase(const char* a, const std::string& lowerB) {
    std::size_t i = 0;
    for (; i < lowerB.size(); ++i) {
        if (a[i] == '\0' || lowerAscii(a[i]) != lowerB[i])
            return false;
    }
    return a[i] == '\0';
}

std::string normalizeKey(const char* key) {
    std::string out;
    if (!key) return out;
    for (const char* p = key; *p; ++p) {
        char c = *p;
        if (c == '\\') c = '/';
        if (c == '/' && (out.empty() || out.back() == '/'))
            continue;
        out.push_back(c);
    }
    while (out.size() >= 2 && out[0] == '.' && out[1] == '/')
        out.erase(0, 2);
    return out;
}

std::uint32_t hashKey(const std::string& lowerKey) {
    std::uint32_t value = 0x811C9DC5u;
    for (std::size_t i = 0; i < lowerKey.size(); ++i) {
        value ^= static_cast<unsigned char>(lowerKey[i]);
        value *= 0x01000193u;
    }
    return value;
}

bool readAtFd(int fd, std::uint32_t offset, void* dst, std::uint32_t length) {
    if (length == 0) return true;
    if (!dst) return false;
    if (::lseek(fd, static_cast<off_t>(offset), SEEK_SET) < 0)
        return false;
    unsigned char* out = static_cast<unsigned char*>(dst);
    std::uint32_t remaining = length;
    while (remaining > 0) {
        int got = static_cast<int>(::read(fd, out, remaining));
        if (got <= 0)
            return false;
        out += got;
        remaining -= static_cast<std::uint32_t>(got);
    }
    return true;
}

void addCandidate(std::vector<std::string>& out, const std::string& path) {
    if (std::find(out.begin(), out.end(), path) == out.end())
        out.push_back(path);
}

void addPathVariants(const std::string& path, std::vector<std::string>& out) {
    addCandidate(out, path);

    const std::size_t colon = path.find(':');
    if (colon != std::string::npos) {
        if (colon + 1 < path.size() && path[colon + 1] != '/' && path[colon + 1] != '\\') {
            addCandidate(out, path.substr(0, colon + 1) + "/" + path.substr(colon + 1));
            addCandidate(out, path.substr(0, colon + 1) + "\\" + path.substr(colon + 1));
        } else if (colon + 1 < path.size()) {
            addCandidate(out, path.substr(0, colon + 1) + path.substr(colon + 2));
        }
        addCandidate(out, path.substr(colon + 1));
    }
    if (path.size() > 2 && path[0] == '.' &&
        (path[1] == '/' || path[1] == '\\')) {
        addCandidate(out, path.substr(2));
    }

    if (startsWithIgnoreCase(path, "cdrom") || startsWithIgnoreCase(path, "cdfs:")) {
        std::string upper = path;
        const std::size_t begin = colon != std::string::npos ? colon + 1 : 0;
        for (std::size_t i = begin; i < upper.size(); ++i) {
            if (upper[i] >= 'a' && upper[i] <= 'z')
                upper[i] = static_cast<char>(upper[i] - 'a' + 'A');
        }
        addCandidate(out, upper);
        addCandidate(out, upper + ";1");
    }
}

bool loadArchiveFromFd(int fd, std::vector<Entry>& outEntries, std::vector<char>& outNames) {
    unsigned char header[kHeaderBytes];
    if (!readAtFd(fd, 0, header, static_cast<std::uint32_t>(kHeaderBytes))) {
        std::printf("[MCPE-PS2] assets.pak: cannot read header\n");
        std::fflush(stdout);
        return false;
    }
    if (std::memcmp(header, kMagic, sizeof(kMagic)) != 0 || readU32(header + 4) != kVersion) {
        std::printf("[MCPE-PS2] assets.pak: not a version %u pak\n", (unsigned)kVersion);
        std::fflush(stdout);
        return false;
    }

    const std::uint32_t entryCount = readU32(header + 8);
    const std::uint32_t tableOffset = readU32(header + 12);
    const std::uint32_t namesOffset = readU32(header + 16);
    const std::uint32_t namesBytes = readU32(header + 20);
    const std::uint64_t tableEnd =
        static_cast<std::uint64_t>(tableOffset) +
        static_cast<std::uint64_t>(entryCount) * kEntryBytes;

    if (entryCount > kMaxEntries || namesBytes > kMaxNamesBytes ||
        tableOffset < kHeaderBytes || namesOffset < tableEnd) {
        std::printf("[MCPE-PS2] assets.pak: header out of range\n");
        std::fflush(stdout);
        return false;
    }

    off_t fileSize = ::lseek(fd, 0, SEEK_END);
    if (fileSize >= 0) {
        const std::uint64_t total = static_cast<std::uint64_t>(fileSize);
        if (static_cast<std::uint64_t>(namesOffset) + namesBytes > total) {
            std::printf("[MCPE-PS2] assets.pak: names out of range\n");
            std::fflush(stdout);
            return false;
        }
    }
    if (::lseek(fd, 0, SEEK_SET) < 0)
        return false;

    std::vector<unsigned char> table(static_cast<std::size_t>(entryCount) * kEntryBytes);
    if (!table.empty() &&
        !readAtFd(fd, tableOffset, table.data(), static_cast<std::uint32_t>(table.size()))) {
        std::printf("[MCPE-PS2] assets.pak: cannot read entry table\n");
        std::fflush(stdout);
        return false;
    }

    std::vector<char> names(static_cast<std::size_t>(namesBytes) + 1u, '\0');
    if (namesBytes != 0 && !readAtFd(fd, namesOffset, names.data(), namesBytes)) {
        std::printf("[MCPE-PS2] assets.pak: cannot read names\n");
        std::fflush(stdout);
        return false;
    }
    names[namesBytes] = '\0';

    std::vector<Entry> entries(entryCount);
    for (std::uint32_t i = 0; i < entryCount; ++i) {
        const unsigned char* record = table.data() + static_cast<std::size_t>(i) * kEntryBytes;
        Entry& entry = entries[i];
        entry.hash = readU32(record);
        entry.nameOffset = readU32(record + 4);
        entry.dataOffset = readU32(record + 8);
        entry.size = readU32(record + 12);
        if (entry.nameOffset >= namesBytes) {
            std::printf("[MCPE-PS2] assets.pak: entry %u name out of range\n", (unsigned)i);
            std::fflush(stdout);
            return false;
        }
        if (fileSize >= 0) {
            const std::uint64_t end = static_cast<std::uint64_t>(entry.dataOffset) + entry.size;
            if (end > static_cast<std::uint64_t>(fileSize)) {
                std::printf("[MCPE-PS2] assets.pak: entry %u data out of range\n", (unsigned)i);
                std::fflush(stdout);
                return false;
            }
        }
    }

    outEntries.swap(entries);
    outNames.swap(names);
    return true;
}

const Entry* findEntryInternal(const char* key) {
    State& s = state();
    if (!s.open || s.entries.empty() || !key)
        return NULL;
    std::string normalized = normalizeKey(key);
    if (normalized.empty())
        return NULL;
    const std::string lowered = asciiLower(normalized);
    const std::uint32_t hash = hashKey(lowered);

    std::vector<Entry>::const_iterator it =
        std::lower_bound(s.entries.begin(), s.entries.end(), hash,
            [](const Entry& entry, std::uint32_t value) { return entry.hash < value; });
    for (; it != s.entries.end() && it->hash == hash; ++it) {
        if (equalsIgnoreCase(s.names.data() + it->nameOffset, lowered))
            return &*it;
    }
    return NULL;
}

void normalizePathSlashes(std::string& path) {
    std::string out;
    out.reserve(path.size());
    for (std::size_t i = 0; i < path.size(); ++i) {
        char c = path[i];
        if (c == '\\') c = '/';
        if (c == '/' && !out.empty() && out.back() == '/')
            continue;
        out.push_back(c);
    }
    while (out.size() >= 2 && out[0] == '.' && out[1] == '/')
        out.erase(0, 2);
    path.swap(out);
}

std::string canonicalDeviceSlash(const std::string& path) {
    const std::size_t colon = path.find(':');
    if (colon != std::string::npos && colon + 1 < path.size() && path[colon + 1] == '/')
        return path.substr(0, colon + 1) + path.substr(colon + 2);
    return path;
}

} // namespace

namespace AssetPak {

bool mountFrom(const char* baseDir) {
    if (state().open)
        return true;
    std::string path = baseDir ? baseDir : "";
    if (!path.empty() && path[path.size() - 1] != '/' && path[path.size() - 1] != '\\' &&
        path[path.size() - 1] != ':')
        path.push_back('/');
    path += kArchiveName;
    return mountFile(path.c_str());
}

bool mountFile(const char* path) {
    if (state().open)
        return true;
    if (!path || !path[0])
        return false;

    std::vector<std::string> candidates;
    addPathVariants(std::string(path), candidates);
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        const std::string& candidate = candidates[i];
        int fd = ::open(candidate.c_str(), O_RDONLY);
        if (fd < 0)
            continue;

        std::vector<Entry> entries;
        std::vector<char> names;
        const bool ok = loadArchiveFromFd(fd, entries, names);
        ::close(fd);
        if (!ok)
            return false;

        State& s = state();
        s.entries.swap(entries);
        s.names.swap(names);
        s.archivePath = candidate;
        s.open = true;
        std::printf("[MCPE-PS2] Assets pak: %s (%u entries)\n",
                    candidate.c_str(), (unsigned)s.entries.size());
        std::fflush(stdout);
        return true;
    }
    return false;
}

bool mounted() {
    return state().open;
}

const char* archivePath() {
    return state().archivePath.c_str();
}

unsigned int entryCount() {
    return static_cast<unsigned int>(state().entries.size());
}

bool resolvePathToKey(const char* path, char* keyOut, std::size_t keyCap) {
    if (!path || !keyOut || keyCap == 0)
        return false;
    keyOut[0] = '\0';

    std::string raw(path);
    if (startsWithIgnoreCase(raw, "pak://")) {
        std::string key = raw.substr(6);
        normalizePathSlashes(key);
        while (key.size() >= 2 && key[0] == '.' && key[1] == '/')
            key.erase(0, 2);
        if (key.size() >= keyCap)
            return false;
        std::memcpy(keyOut, key.c_str(), key.size() + 1);
        return true;
    }

    normalizePathSlashes(raw);
    const std::string p = canonicalDeviceSlash(raw);

    std::string base = ps2GetAssetRoot() ? ps2GetAssetRoot() : "";
    normalizePathSlashes(base);
    const std::string cb = canonicalDeviceSlash(base);

    bool matched = false;
    std::string key;

    if (!cb.empty()) {
        if (cb[cb.size() - 1] == '/') {
            if (startsWithIgnoreCase(p, cb)) {
                key = p.substr(cb.size());
                matched = true;
            } else if (p == cb.substr(0, cb.size() - 1)) {
                key.clear();
                matched = true;
            }
        } else {
            if (p == cb) {
                key.clear();
                matched = true;
            } else if (p.size() > cb.size() && startsWithIgnoreCase(p, cb) && p[cb.size()] == '/') {
                key = p.substr(cb.size() + 1);
                matched = true;
            }
        }
    }

    if (!matched) {
        std::string rel = p;
        if (!rel.empty() && rel[0] == '/')
            rel.erase(0, 1);
        if (startsWithIgnoreCase(rel, "data/")) {
            key = rel.substr(5);
            matched = true;
        } else if (startsWithIgnoreCase(rel, "data") && rel.size() == 4) {
            key.clear();
            matched = true;
        }
    }

    if (!matched)
        return false;
    if (key.size() >= keyCap)
        return false;
    std::memcpy(keyOut, key.c_str(), key.size() + 1);
    return true;
}

bool findEntry(const char* key, unsigned int* dataOffset, unsigned int* size) {
    const Entry* entry = findEntryInternal(key);
    if (!entry)
        return false;
    if (dataOffset) *dataOffset = entry->dataOffset;
    if (size) *size = entry->size;
    return true;
}

bool readEntry(const char* key, unsigned int offset, void* dst, unsigned int length) {
    const Entry* entry = findEntryInternal(key);
    if (!entry || offset > entry->size || length > entry->size - offset)
        return false;
    if (length == 0)
        return true;
    int fd = ::open(state().archivePath.c_str(), O_RDONLY);
    if (fd < 0)
        return false;
    const bool ok = readAtFd(fd, entry->dataOffset + offset, dst, length);
    ::close(fd);
    return ok;
}

int openReadFd(const char* key, unsigned int* dataOffset, unsigned int* size) {
    const Entry* entry = findEntryInternal(key);
    if (!entry)
        return -1;
    int fd = ::open(state().archivePath.c_str(), O_RDONLY);
    if (fd < 0)
        return -1;
    if (dataOffset) *dataOffset = entry->dataOffset;
    if (size) *size = entry->size;
    return fd;
}

bool listChildren(const char* directoryKey, std::vector<std::string>& out) {
    State& s = state();
    if (!s.open)
        return false;
    std::string prefix = normalizeKey(directoryKey);
    if (!prefix.empty())
        prefix.push_back('/');
    const std::string lowerPrefix = asciiLower(prefix);

    bool any = false;
    for (std::size_t n = 0; n < s.entries.size(); ++n) {
        const Entry& entry = s.entries[n];
        const char* entryName = s.names.data() + entry.nameOffset;
        bool match = true;
        for (std::size_t i = 0; i < lowerPrefix.size(); ++i) {
            if (entryName[i] == '\0' || lowerAscii(entryName[i]) != lowerPrefix[i]) {
                match = false;
                break;
            }
        }
        if (!match)
            continue;
        any = true;
        const char* rest = entryName + lowerPrefix.size();
        if (!rest[0])
            continue;
        const char* slash = std::strchr(rest, '/');
        std::string child = slash ? std::string(rest, static_cast<std::size_t>(slash - rest))
                                  : std::string(rest);
        if (child.empty())
            continue;
        if (std::find(out.begin(), out.end(), child) == out.end())
            out.push_back(child);
    }
    return any;
}

bool isDirectory(const char* key) {
    if (findEntryInternal(key) != NULL)
        return false;
    std::vector<std::string> children;
    return listChildren(key, children);
}

} // namespace AssetPak

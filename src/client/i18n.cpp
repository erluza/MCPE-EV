#include "client/i18n.h"
#include "platform/path.h"
#include "platform/compat/ps2_file_compat.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

struct LangDef {
    const char* code;
    const char* name;
};

static const LangDef kLangs[I18N_LANG_COUNT] = {
    { "en_US", "English" },
    { "es_ES", "Español (España)" },
    { "es_419", "Español (LatAm)" },
    { "es_AR", "Español (Argentina)" },
    { "es_UY", "Español (Uruguay)" },
    { "es_VE", "Español (Venezuela)" },
    { "de_DE", "Deutsch" },
    { "fr_FR", "Français (France)" },
    { "fr_CA", "Français (Canada)" },
    { "it_IT", "Italiano" },
    { "pt_BR", "Português (Brasil)" },
    { "pt_PT", "Português (Portugal)" },
};

typedef std::map<std::string, std::string> LangMap;

struct RevEntry {
    std::string en;
    std::string tr;
};

static LangMap g_en;
static LangMap g_cur;
static std::vector<RevEntry> g_rev;
static std::vector<int> g_hash;
static int  g_curLang = 0;
static bool g_initialized = false;

static void loadLangMap(const char* rel, LangMap& out) {
    out.clear();
    FILE* f = fopen(assetPath(rel), "rb");
    if (!f) f = fopen(rel, "rb");
    if (!f) return;

    char line[1024];
    bool first = true;
    while (fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        char* p = line;
        if (first) {
            first = false;
            if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF)
                p += 3;
        }
        if (!p[0] || p[0] == '#') continue;
        char* eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';
        if (!p[0]) continue;
        out[p] = eq + 1;
    }
    fclose(f);
}

static int keyPriority(const char* key) {
    static const char* const kPrefixes[] = {
        "mcp.", "gui.", "menu.", "selectWorld.", "options.", "container.",
        "tile.", "item.", "key.", "controls.", "addServer.", "selectServer.",
        "multiplayer.", "gameMode.", "deathScreen.", "death.", "generator."
    };
    for (unsigned i = 0; i < sizeof(kPrefixes) / sizeof(kPrefixes[0]); i++) {
        size_t len = strlen(kPrefixes[i]);
        if (strncmp(key, kPrefixes[i], len) == 0) return (int)i;
    }
    return (int)(sizeof(kPrefixes) / sizeof(kPrefixes[0]));
}

static unsigned int hashStr(const char* s) {
    unsigned int h = 2166136261u;
    for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
        h ^= (unsigned int)*p;
        h *= 16777619u;
    }
    return h;
}

static void rebuildReverseMap() {
    g_rev.clear();
    g_hash.clear();
    if (g_curLang == 0 || g_cur.empty() || g_en.empty()) return;

    struct Best {
        int prio;
        std::string tr;
        Best() : prio(99) {}
    };
    std::map<std::string, Best> best;
    for (LangMap::const_iterator it = g_cur.begin(); it != g_cur.end(); ++it) {
        LangMap::const_iterator e = g_en.find(it->first);
        if (e == g_en.end() || e->second.empty() || it->second.empty()) continue;
        if (it->second == e->second) continue;
        int prio = keyPriority(it->first.c_str());
        std::map<std::string, Best>::iterator b = best.find(e->second);
        if (b == best.end()) {
            Best entry;
            entry.prio = prio;
            entry.tr = it->second;
            best.insert(std::make_pair(e->second, entry));
        } else if (prio < b->second.prio) {
            b->second.prio = prio;
            b->second.tr = it->second;
        }
    }

    g_rev.reserve(best.size());
    for (std::map<std::string, Best>::const_iterator it = best.begin(); it != best.end(); ++it) {
        RevEntry e;
        e.en = it->first;
        e.tr = it->second.tr;
        g_rev.push_back(e);
    }

    size_t slots = 16;
    while (slots < g_rev.size() * 2) slots <<= 1;
    g_hash.assign(slots, -1);
    const unsigned int mask = (unsigned int)(slots - 1);
    for (unsigned int i = 0; i < g_rev.size(); i++) {
        unsigned int b = hashStr(g_rev[i].en.c_str()) & mask;
        while (g_hash[b] >= 0) b = (b + 1) & mask;
        g_hash[b] = (int)i;
    }
}

} // namespace

void i18nInit() {
    if (g_initialized) return;
    g_initialized = true;
    loadLangMap("data/lang/en_US.lang", g_en);
    i18nSetLanguage(0);
}

int i18nCount() { return I18N_LANG_COUNT; }
int i18nCurrent() { return g_curLang; }

const char* i18nCode(int index) {
    if (index < 0 || index >= I18N_LANG_COUNT) index = 0;
    return kLangs[index].code;
}

const char* i18nName(int index) {
    if (index < 0 || index >= I18N_LANG_COUNT) index = 0;
    return kLangs[index].name;
}

void i18nSetLanguage(int index) {
    if (index < 0 || index >= I18N_LANG_COUNT) index = 0;
    g_curLang = index;
    g_cur.clear();
    g_rev.clear();
    g_hash.clear();
    if (index == 0) return;
    char rel[64];
    snprintf(rel, sizeof(rel), "data/lang/%s.lang", kLangs[index].code);
    loadLangMap(rel, g_cur);
    rebuildReverseMap();
}

const char* i18nGet(const char* key, const char* fallback) {
    if (!key) return fallback ? fallback : "";
    if (g_curLang != 0 && !g_cur.empty()) {
        LangMap::const_iterator it = g_cur.find(key);
        if (it != g_cur.end() && !it->second.empty()) return it->second.c_str();
    }
    LangMap::const_iterator e = g_en.find(key);
    if (e != g_en.end() && !e->second.empty()) return e->second.c_str();
    return fallback ? fallback : key;
}

const char* i18nText(const char* text) {
    if (!text || !text[0] || g_curLang == 0 || g_hash.empty() || g_rev.empty())
        return text;
    const unsigned int mask = (unsigned int)(g_hash.size() - 1);
    unsigned int b = hashStr(text) & mask;
    while (g_hash[b] >= 0) {
        const RevEntry& e = g_rev[g_hash[b]];
        if (strcmp(e.en.c_str(), text) == 0)
            return e.tr.c_str();
        b = (b + 1) & mask;
    }
    return text;
}

const char* i18nFormat(const char* englishTemplate, ...) {
    static char bufs[4][256];
    static int nextBuf = 0;
    char* out = bufs[nextBuf];
    nextBuf = (nextBuf + 1) & 3;
    const char* tmpl = i18nText(englishTemplate);
    if (!tmpl) tmpl = englishTemplate ? englishTemplate : "";
    va_list ap;
    va_start(ap, englishTemplate);
    vsnprintf(out, 256, tmpl, ap);
    va_end(ap);
    out[255] = '\0';
    return out;
}

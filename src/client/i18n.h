#ifndef MCPSP_CLIENT_I18N_H
#define MCPSP_CLIENT_I18N_H

// Lightweight localization layer. Language files use the MCPE/Java
// "key=value" .lang format in data/lang/<code>.lang.
enum {
    I18N_LANG_COUNT = 12
};

void i18nInit();
int  i18nCount();
int  i18nCurrent();
const char* i18nCode(int index);
const char* i18nName(int index);
void i18nSetLanguage(int index);

// Key lookup (falls back to English, then to the supplied fallback).
const char* i18nGet(const char* key, const char* fallback = 0);

// English display-text lookup used by the UI layer. Returns the original
// pointer when no translation exists for the active language.
const char* i18nText(const char* english);

// Looks up an English format template and formats into a rotating buffer.
const char* i18nFormat(const char* englishTemplate, ...);

#endif

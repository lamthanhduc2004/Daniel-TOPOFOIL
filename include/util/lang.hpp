#pragma once

#include <initializer_list>
#include <string>

namespace Language {
    void Load();
    std::string LanguageEntry(std::string key);
    std::string GetRandomMsg();
    std::string GetRemoteHeaderLanguage();
    inline constexpr const char* kVietnameseFont = "romfs:/fonts/BeVietnamPro-Regular.ttf";
    // The English text is the key, and what is shown in languages without it. {0},
    // {1}... stand for the values.
    std::string Translate(const std::string& english, std::initializer_list<std::string> values = {});
}

inline std::string Tr(const std::string& english, std::initializer_list<std::string> values = {}) {
    return Language::Translate(english, values);
}

inline std::string operator ""_lang (const char* key, size_t size) {
    return Language::LanguageEntry(std::string(key, size));
}

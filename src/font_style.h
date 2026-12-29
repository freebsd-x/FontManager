#pragma once

// A font's weight and slant, from what its style is called: "SemiCondensed ExtraBold Italic".

#include <cstdint>
#include <string_view>

namespace font_style {

constexpr bool has(std::string_view s, std::string_view word) {      // (word: small letters; spaces and "-" don't count)
    for (size_t from = 0; from < s.size(); ++from) {
        size_t i = from, k = 0;
        for (; i < s.size() && k < word.size(); ++i) {
            const char c = s[i] >= 'A' && s[i] <= 'Z' ? static_cast<char>(s[i] + 32) : s[i];
            if (k && (c == ' ' || c == '-')) continue;
            if (c != word[k]) break;
            ++k;
        }
        if (k == word.size()) return true;
    }
    return false;
}
constexpr uint16_t weight(std::string_view style) {
    constexpr struct { std::string_view name; uint16_t weight; } kNames[] = {      // (those with another inside them first)
        {"extralight", 200}, {"ultralight", 200}, {"demilight", 350}, {"semilight", 350}, {"extrabold", 800}, {"ultrabold", 800}, {"semibold", 600}, {"demibold", 600},
        {"extrablack", 900}, {"thin", 100}, {"hairline", 100}, {"light", 300}, {"medium", 500}, {"bold", 700}, {"black", 900}, {"heavy", 900}, {"demi", 600}};
    for (const auto& n : kNames) if (has(style, n.name)) return n.weight;
    return 400;
}
constexpr bool slanted(std::string_view style) { return has(style, "italic") || has(style, "oblique"); }

static_assert(weight("Regular") == 400 && weight("") == 400 && weight("Condensed") == 400 && weight("Book Oblique") == 400);
static_assert(weight("Bold") == 700 && weight("SemiCondensed ExtraBold") == 800 && weight("Extra Bold") == 800 && weight("Semi-Bold Italic") == 600);
static_assert(weight("ExtraLight") == 200 && weight("Light") == 300 && weight("DemiLight") == 350 && weight("Thin") == 100 && weight("BLACK") == 900);
static_assert(slanted("Bold Italic") && slanted("Oblique") && !slanted("Bold"));

}  // namespace font_style

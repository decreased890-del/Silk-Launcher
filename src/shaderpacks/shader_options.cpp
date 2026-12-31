#include "falcon/shaderpacks/shader_options.hpp"

#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>

namespace falcon {
namespace {

bool word(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

std::size_t skipSpace(const std::string& s, std::size_t at) {
    while (at < s.size() && (s[at] == ' ' || s[at] == '\t' || s[at] == '\r')) ++at;
    return at;
}

std::string readWord(const std::string& s, std::size_t& at) {
    const std::size_t from = at;
    while (at < s.size() && word(s[at])) ++at;
    return s.substr(from, at - from);
}

// What an option line holds and where: its name and the span of its value (empty for a switch).
struct Line {
    bool found = false;
    bool isConst = false;
    bool off = false;  // the line is commented out
    std::string name;
    std::size_t comment = std::string::npos;  // where the "//" of a switched-off line is
    std::size_t valueFrom = 0, valueTo = 0;
    std::vector<std::string> choices;
};

std::vector<std::string> choicesOf(const std::string& s, std::size_t from) {
    std::vector<std::string> choices;
    const std::size_t comment = s.find("//", from);
    if (comment == std::string::npos) return choices;
    const std::size_t open = s.find('[', comment);
    const std::size_t close = open == std::string::npos ? open : s.find(']', open);
    if (close == std::string::npos) return choices;
    std::istringstream in(s.substr(open + 1, close - open - 1));
    for (std::string item; in >> item;) choices.push_back(item);
    return choices;
}

Line optionLine(const std::string& s) {
    Line line;
    std::size_t at = skipSpace(s, 0);
    if (s.compare(at, 2, "//") == 0) {
        line.off = true;
        line.comment = at;
        at = skipSpace(s, at + 2);
    }
    if (at < s.size() && s[at] == '#') {
        at = skipSpace(s, at + 1);
        if (readWord(s, at) != "define") return line;
        at = skipSpace(s, at);
        line.name = readWord(s, at);
        if (line.name.empty() || (at < s.size() && s[at] == '(')) return line;  // (a macro with arguments)
        const std::size_t value = skipSpace(s, at);
        if (value >= s.size() || s.compare(value, 2, "//") == 0) {
            line.found = true;  // a switch
            line.valueFrom = line.valueTo = 0;
            return line;
        }
        std::size_t end = value;
        while (end < s.size() && s[end] != ' ' && s[end] != '\t' && s[end] != '\r' && s.compare(end, 2, "//") != 0) ++end;
        line.valueFrom = value;
        line.valueTo = end;
    } else {
        if (line.off || readWord(s, at) != "const") return line;
        line.isConst = true;
        at = skipSpace(s, at);
        const std::string type = readWord(s, at);
        if (type != "int" && type != "float" && type != "bool") return line;
        at = skipSpace(s, at);
        line.name = readWord(s, at);
        at = skipSpace(s, at);
        if (line.name.empty() || at >= s.size() || s[at] != '=') return line;
        const std::size_t value = skipSpace(s, at + 1);
        const std::size_t end = s.find(';', value);
        if (end == std::string::npos) return line;
        line.valueFrom = value;
        line.valueTo = end;
    }
    line.choices = choicesOf(s, line.valueTo);
    line.found = !line.choices.empty();  // (a value with no list is not for the player to change)
    return line;
}

// The names the pack's conditions ask about: a switch nothing asks about is not an option.
void collectAsked(const std::string& s, std::set<std::string>& asked, std::set<std::string>& guards) {
    std::size_t at = skipSpace(s, 0);
    if (at >= s.size() || s[at] != '#') return;
    at = skipSpace(s, at + 1);
    const std::string directive = readWord(s, at);
    if (directive != "ifdef" && directive != "ifndef" && directive != "if" && directive != "elif") return;
    const std::size_t comment = s.find("//", at);
    while (at < s.size() && at < comment) {
        if (!word(s[at])) {
            ++at;
            continue;
        }
        const std::string name = readWord(s, at);
        asked.insert(name);
        if (directive == "ifndef") guards.insert(name);
    }
}

std::map<std::string, std::string> keyValues(const std::string& text) {
    std::map<std::string, std::string> values;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t eq = line.find('=');
        if (eq != std::string::npos && !line.empty() && line[0] != '#') values[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return values;
}

// Without the game's colour codes (a section sign and a letter).
std::string plain(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (static_cast<unsigned char>(s[i]) == 0xC2 && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0xA7) {
            i += 2;
            continue;
        }
        out += s[i];
    }
    return out;
}

}  // namespace

std::vector<ShaderOption> parseShaderOptions(const std::vector<std::pair<std::string, std::string>>& files, const std::string& screens,
                                             const std::string& lang) {
    std::set<std::string> asked, guards, listed;
    for (const auto& [name, text] : files) {
        std::istringstream in(text);
        for (std::string line; std::getline(in, line);) collectAsked(line, asked, guards);
    }
    for (const auto& [key, value] : keyValues(screens)) {
        if (key.rfind("screen", 0) != 0 || key.find(".columns") != std::string::npos) continue;
        std::istringstream in(value);
        for (std::string item; in >> item;) {
            // (the profile selector is written as <profile> in screen lines)
            listed.insert(item == "<profile>" ? "profile" : item);
        }
    }
    // shaders.properties' profile.NAME = OPT=value ... lines (in the order the file writes them).
    std::vector<std::pair<std::string, std::vector<std::pair<std::string, std::string>>>> profiles;
    {
        std::istringstream in(screens);
        for (std::string line; std::getline(in, line);) {
            const std::size_t first = line.find_first_not_of(" \t\r");
            if (first == std::string::npos || line.compare(first, 8, "profile.") != 0) continue;
            const std::size_t eq = line.find('=', first + 8);
            if (eq == std::string::npos) continue;
            std::string name = line.substr(first + 8, eq - (first + 8));
            while (!name.empty() && (name.back() == ' ' || name.back() == '\t' || name.back() == '\r')) name.pop_back();
            if (name.empty() || name == "comment") continue;
            std::vector<std::pair<std::string, std::string>> values;
            std::istringstream tokens(line.substr(eq + 1));
            bool valid = true;
            for (std::string item; tokens >> item;) {
                const std::size_t assign = item.find('=');
                if (assign == std::string::npos || assign == 0 || assign + 1 >= item.size()) {
                    valid = false;
                    break;
                }
                values.emplace_back(item.substr(0, assign), item.substr(assign + 1));
            }
            if (valid && !values.empty()) profiles.emplace_back(std::move(name), std::move(values));
        }
    }
    const std::map<std::string, std::string> words = keyValues(lang);
    std::vector<ShaderOption> options;
    std::set<std::string> seen;
    for (const auto& [file, text] : files) {
        std::istringstream in(text);
        for (std::string source; std::getline(in, source);) {
            const Line line = optionLine(source);
            if (!line.found || seen.count(line.name) != 0) continue;
            const bool toggle = !line.isConst && line.valueTo == 0;
            if (toggle && (asked.count(line.name) == 0 || guards.count(line.name) != 0)) continue;
            if (!listed.empty() && listed.count(line.name) == 0) continue;
            seen.insert(line.name);
            ShaderOption option;
            option.name = line.name;
            option.toggle = toggle;
            if (toggle) {
                option.value = line.off ? "false" : "true";
                option.choices = {"false", "true"};
            } else {
                option.value = source.substr(line.valueFrom, line.valueTo - line.valueFrom);
                option.choices = line.choices;
                if (std::find(option.choices.begin(), option.choices.end(), option.value) == option.choices.end()) option.choices.insert(option.choices.begin(), option.value);
            }
            const auto label = words.find("option." + line.name);
            option.label = label != words.end() ? plain(label->second) : line.name;
            for (const std::string& choice : option.choices) {
                const auto found = words.find("value." + line.name + "." + choice);
                option.labels.push_back(found != words.end() ? plain(found->second) : toggle ? (choice == "true" ? "On" : "Off") : choice);
            }
            options.push_back(std::move(option));
        }
    }
    if (!profiles.empty() && (listed.empty() || listed.count("profile") != 0) && seen.count("profile") == 0) {
        ShaderOption option;
        option.name = "profile";
        option.profile = true;
        const auto label = words.find("option.profile");
        option.label = label != words.end() ? plain(label->second) : "Profile";
        std::map<std::string, std::string> defaults;
        for (const ShaderOption& other : options) defaults[other.name] = other.value;
        std::string matched;
        for (auto& [name, values] : profiles) {
            option.choices.push_back(name);
            option.profileValues.emplace(name, values);
            const auto named = words.find("profile." + name);
            option.labels.push_back(named != words.end() ? plain(named->second) : name);
            bool matches = matched.empty();
            for (const auto& [target, value] : values) {
                const auto at = defaults.find(target);
                if (at != defaults.end() && at->second != value) matches = false;
            }
            if (matches) matched = name;
        }
        option.value = matched;
        option.choices.push_back("Custom");
        const auto custom = words.find("profile.Custom");
        option.labels.push_back(custom != words.end() ? plain(custom->second) : "Custom");
        options.insert(options.begin(), std::move(option));
    }
    return options;
}

std::string matchingShaderProfile(const std::vector<ShaderOption>& options, const std::map<std::string, std::string>& chosen) {
    const ShaderOption* profile = nullptr;
    for (const ShaderOption& option : options) {
        if (option.profile) {
            profile = &option;
            break;
        }
    }
    if (profile == nullptr) return {};
    const auto valueOf = [&chosen](const std::string& name, const std::string& fallback) {
        const auto it = chosen.find(name);
        return it != chosen.end() ? it->second : fallback;
    };
    for (const std::string& choice : profile->choices) {
        if (choice == "Custom") continue;
        const auto values = profile->profileValues.find(choice);
        if (values == profile->profileValues.end()) continue;
        bool matches = true;
        for (const auto& [target, value] : values->second) {
            std::string fallback;
            bool known = false;
            for (const ShaderOption& option : options) {
                if (option.name == target) {
                    fallback = option.value;
                    known = true;
                    break;
                }
            }
            if (known && valueOf(target, fallback) != value) {
                matches = false;
                break;
            }
        }
        if (matches) return choice;
    }
    return "Custom";
}

void chooseShaderProfile(const std::vector<ShaderOption>& options, std::map<std::string, std::string>& chosen, const std::string& profile) {
    const ShaderOption* selector = nullptr;
    for (const ShaderOption& option : options) {
        if (option.profile) {
            selector = &option;
            break;
        }
    }
    if (selector == nullptr) return;
    std::set<std::string> managed;
    for (const auto& [name, values] : selector->profileValues) {
        for (const auto& [target, value] : values) managed.insert(target);
    }
    for (const std::string& target : managed) chosen.erase(target);
    if (const auto values = selector->profileValues.find(profile); values != selector->profileValues.end()) {
        std::map<std::string, std::string> defaults;
        for (const ShaderOption& option : options) defaults[option.name] = option.value;
        for (const auto& [target, value] : values->second) {
            const auto at = defaults.find(target);
            if (at != defaults.end() && at->second == value) continue;  // (the default declares nothing)
            chosen[target] = value;
        }
    }
    chosen[selector->name] = profile;
}

std::string applyShaderOptions(const std::string& text, const std::map<std::string, std::string>& chosen) {
    std::string out;
    out.reserve(text.size());
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t end = text.find('\n', start);
        std::string source = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
        const Line line = optionLine(source);
        if (line.found) {
            const auto it = chosen.find(line.name);
            if (it != chosen.end()) {
                if (!line.isConst && line.valueTo == 0) {
                    if (it->second == "true" && line.off) source.erase(line.comment, 2);
                    else if (it->second == "false" && !line.off) source.insert(0, "//");
                } else if (!line.off) {
                    source.replace(line.valueFrom, line.valueTo - line.valueFrom, it->second);
                }
            }
        }
        out += source;
        if (end == std::string::npos) break;
        out += '\n';
        start = end + 1;
    }
    return out;
}

}  // namespace falcon

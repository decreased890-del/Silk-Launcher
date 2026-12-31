#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace falcon {

// One setting of a shader pack, written in its GLSL as Iris and OptiFine read it: `#define NAME value // [a b c]`,
// `const float name = value; // [a b c]`, or a `#define NAME` / `//#define NAME` switch that some #ifdef asks about.
struct ShaderOption {
    std::string name;
    std::string label;                 // the pack's lang file's word for it, else the name
    std::string value;                 // what the pack ships with ("true" / "false" for a switch)
    std::vector<std::string> choices;  // {"false", "true"} for a switch
    std::vector<std::string> labels;   // one for each choice
    bool toggle = false;
    // (`profile`: shaders.properties' profile.NAME = OPT=value lines: one setting that sets several;
    // choices are the profiles plus "Custom"; this holds what each profile sets.)
    bool profile = false;
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> profileValues;
};

// The options of a pack from its GLSL files (name, text). `screens` is shaders.properties: when it has "screen" lines, only the
// options they list are shown. `lang` is shaders/lang/en_us.lang. In the order they are first written.
[[nodiscard]] std::vector<ShaderOption> parseShaderOptions(const std::vector<std::pair<std::string, std::string>>& files, const std::string& screens,
                                                           const std::string& lang);
// A file's text with the chosen values written into its option lines.
[[nodiscard]] std::string applyShaderOptions(const std::string& text, const std::map<std::string, std::string>& chosen);
// The profile (as the `profile` option names its choices) that the chosen values add up to; "Custom"
// when they match none of the pack's profiles (and "" when the pack has no profile option).
[[nodiscard]] std::string matchingShaderProfile(const std::vector<ShaderOption>& options, const std::map<std::string, std::string>& chosen);
// Pick a profile: everything any profile sets goes back to the pack's default, then this profile's values are applied.
void chooseShaderProfile(const std::vector<ShaderOption>& options, std::map<std::string, std::string>& chosen, const std::string& profile);

}  // namespace falcon

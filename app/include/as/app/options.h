// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#pragma once

#include "as/expected.h"

#include <concepts>
#include <cstdint>
#include <iosfwd>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

namespace as {

class Options;

/**
 * @brief Why `Options::value` could not return a value.
 *
 * `NotDeclared`: no option has this name. `NotSpecified`: the option is declared but was not on the command line.
 * `WrongType`: the option is declared with another type than the one asked for.
 */
enum class OptionError : unsigned char
{
    NotDeclared,  ///< No option has this name.
    NotSpecified, ///< The option is declared but was not on the command line.
    WrongType,    ///< The option is declared with another type than the one asked for.
};

/**
 * @brief The command line could not be parsed.
 *
 * An unknown option, a missing or malformed value, and so on.
 */
struct ParseError
{
    std::string message; ///< A one-line description for the user.
};

namespace detail {

/** @brief The declared type of an option, as a runtime tag. */
enum class OptionKind : unsigned char
{
    Bool,
    Int,
    Int64,
    Double,
    String,
    Strings,
};

/** @brief The stored value of a parsed option. The alternatives are in the order of OptionKind. */
using OptionValue = std::variant<bool, int, std::int64_t, double, std::string, std::vector<std::string>>;

template<typename T>
inline constexpr bool isOptionType = std::same_as<T, bool> || std::same_as<T, int> || std::same_as<T, std::int64_t> ||
                                     std::same_as<T, double> || std::same_as<T, std::string> || std::same_as<T, std::vector<std::string>>;

template<typename T>
[[nodiscard]] constexpr OptionKind optionKindOf() noexcept
{
    if constexpr (std::same_as<T, bool>) {
        return OptionKind::Bool;
    } else if constexpr (std::same_as<T, int>) {
        return OptionKind::Int;
    } else if constexpr (std::same_as<T, std::int64_t>) {
        return OptionKind::Int64;
    } else if constexpr (std::same_as<T, double>) {
        return OptionKind::Double;
    } else if constexpr (std::same_as<T, std::string>) {
        return OptionKind::String;
    } else {
        return OptionKind::Strings;
    }
}

/** @brief Lets the built-in options (AS-AP-006 to AS-AP-008) use the names that Options::add reserves. Internal. */
struct BuiltinOptionAccess;

/** @brief Declare a built-in option, which may use a reserved name and may come after freeze(). Internal. */
void declareBuiltinOption(Options& options, std::string_view name, std::string_view help, OptionKind kind);

} // namespace detail

/**
 * @brief The types an option can have (AS-OP-001).
 *
 * `bool`, `int`, `std::int64_t`, `double`, `std::string` and `std::vector<std::string>`.
 */
template<typename T>
concept OptionType = detail::isOptionType<T>;

/**
 * @brief The command-line options of an application.
 *
 * Options are declared before the application runs and read once it starts. Declare every option with `add<T>()`, then
 * parse the command line, then read the values. Options is neither copyable nor movable. No member throws. Parsing uses
 * Boost.Program_options, but no Boost header is included here, so a user of `//app` needs no Boost include path
 * (AS-OP-006).
 *
 * @par Thread-safety
 * `Options` is not thread-safe: use it from one thread at a time, or only const members after `parse()`.
 */
class Options
{
public:
    Options();
    ~Options();

    Options(const Options&) = delete;
    Options& operator=(const Options&) = delete;
    Options(Options&&) = delete;
    Options& operator=(Options&&) = delete;

    /**
     * @brief Declares an option of type `T` (AS-OP-001).
     *
     * `name` is `"long"` or `"long,s"` with one short letter (AS-OP-002). `help` is the text `printHelp` shows. A
     * `bool` option is a flag without a value; a `std::vector<std::string>` option takes one or more values and may be
     * repeated.
     *
     * Contract violation (abort, AS-OP-003): a malformed `name`, a long name or short letter that is already declared
     * or that a built-in option uses (`help,h`, `version,v`, `log-level`), or a call after `freeze()`.
     */
    template<OptionType T>
    void add(std::string_view name, std::string_view help)
    {
        declare(name, help, detail::optionKindOf<T>());
    }

    /**
     * @brief Marks the declarations as complete.
     *
     * Every later `add` is a contract violation (AS-OP-003). The application calls this when `run()` starts; `parse()`
     * and the readers keep working.
     */
    void freeze() noexcept;

    /**
     * @brief Parses a command line in the `main(argc, argv)` convention.
     *
     * `argv[0]` is the program name and is skipped. The result of an earlier parse is discarded. On failure the values
     * read afterwards are unspecified, so do not use them. Does not throw.
     *
     * @param argc Number of entries in `argv`.
     * @param argv The arguments.
     * @return Nothing on success, otherwise the reason for the failure.
     */
    [[nodiscard]] Expected<void, ParseError> parse(int argc, const char* const* argv);

    /**
     * @brief Writes the usage text to `out`.
     *
     * One line per declared option, with its names and help.
     */
    void printHelp(std::ostream& out) const;

    /**
     * @brief Whether the option was on the command line of the last `parse()`.
     *
     * `true` only if the option, named by its long name, was on the command line. `false` for a name that was never
     * declared (AS-OP-004).
     */
    [[nodiscard]] bool isSpecified(std::string_view name) const noexcept;

    /**
     * @brief The value of the option named `name` (its long name).
     *
     * Otherwise `NotDeclared`, `NotSpecified` or `WrongType` (AS-OP-005).
     */
    template<OptionType T>
    [[nodiscard]] Expected<T, OptionError> value(std::string_view name) const
    {
        const detail::OptionValue* stored = nullptr;
        if (const OptionError error = lookup(name, detail::optionKindOf<T>(), stored); stored == nullptr) {
            return Unexpected{error};
        }
        return std::get<T>(*stored);
    }

    /**
     * @brief Like `value(name)`, but returns `fallback` instead of an error.
     *
     * This includes an undeclared name or a type mismatch, which are programming errors that the caller then does not
     * see (AS-OP-005).
     */
    template<OptionType T>
    [[nodiscard]] T value(std::string_view name, T fallback) const
    {
        const detail::OptionValue* stored = nullptr;
        static_cast<void>(lookup(name, detail::optionKindOf<T>(), stored));
        return stored == nullptr ? std::move(fallback) : std::get<T>(*stored);
    }

private:
    friend struct detail::BuiltinOptionAccess;

    class Impl;

    void declare(std::string_view name, std::string_view help, detail::OptionKind kind);
    void declareBuiltin(std::string_view name, std::string_view help, detail::OptionKind kind);

    /** @brief Set @p stored to the parsed value, or to null, and return why there is none. */
    [[nodiscard]] OptionError lookup(std::string_view name, detail::OptionKind kind, const detail::OptionValue*& stored) const noexcept;

    std::unique_ptr<Impl> m_impl;
};

} // namespace as

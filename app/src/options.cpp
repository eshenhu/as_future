// SPDX-License-Identifier: MIT
// Copyright (c) 2026 eshenhu

#include "as/app/options.h"

#include "as/assert.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <map>
#include <ostream>
#include <set>
#include <utility>

#include <boost/program_options.hpp>

namespace as {

namespace po = boost::program_options;

namespace {

/// Splits `"long"` or `"long,s"`. Returns false for any other form.
bool splitName(std::string_view name, std::string_view& longName, char& shortLetter)
{
    const std::size_t comma = name.find(',');
    longName = name.substr(0, comma);
    shortLetter = '\0';
    if (longName.empty() || longName.find_first_of(" \t=") != std::string_view::npos || longName.front() == '-') {
        return false;
    }
    if (comma == std::string_view::npos) {
        return true;
    }
    const std::string_view letter = name.substr(comma + 1);
    if (letter.size() != 1 || std::isalpha(static_cast<unsigned char>(letter.front())) == 0) {
        return false;
    }
    shortLetter = letter.front();
    return true;
}

/// The long names of the built-in options (AS-AP-006 to AS-AP-008), which AS-OP-003 reserves.
bool isReservedLongName(std::string_view longName)
{
    return longName == "help" || longName == "version" || longName == "log-level";
}

/// The short letters of the built-in options (`-h`, `-v`).
bool isReservedShortLetter(char letter)
{
    return letter == 'h' || letter == 'v';
}

/// Reads the parsed value of `kind` from `variable`. The kind is the one the option was declared with, so no cast throws.
detail::OptionValue extract(detail::OptionKind kind, const po::variable_value& variable)
{
    using detail::OptionKind;
    switch (kind) {
    case OptionKind::Bool:
        return variable.as<bool>();
    case OptionKind::Int:
        return variable.as<int>();
    case OptionKind::Int64:
        return variable.as<std::int64_t>();
    case OptionKind::Double:
        return variable.as<double>();
    case OptionKind::String:
        return variable.as<std::string>();
    case OptionKind::Strings:
        return variable.as<std::vector<std::string>>();
    }
    fail("unknown option kind {}", static_cast<int>(kind));
}

const po::value_semantic* makeSemantic(detail::OptionKind kind)
{
    using detail::OptionKind;
    switch (kind) {
    case OptionKind::Bool:
        return po::value<bool>()->zero_tokens()->implicit_value(true);
    case OptionKind::Int:
        return po::value<int>();
    case OptionKind::Int64:
        return po::value<std::int64_t>();
    case OptionKind::Double:
        return po::value<double>();
    case OptionKind::String:
        return po::value<std::string>();
    case OptionKind::Strings:
        return po::value<std::vector<std::string>>()->multitoken();
    }
    fail("unknown option kind {}", static_cast<int>(kind));
}

} // namespace

class Options::Impl
{
public:
    void declare(std::string_view name, std::string_view help, detail::OptionKind kind, bool builtin)
    {
        assertThat(builtin || !m_frozen, R"(Options::add("{}"): options cannot be declared after the application started)", name);
        std::string_view longName;
        char shortLetter = '\0';
        assertThat(splitName(name, longName, shortLetter),
                   R"(Options::add("{}"): the name must be "long" or "long,s" with one short letter)", name);
        assertThat(builtin || !isReservedLongName(longName), R"(Options::add("{}"): the name is used by a built-in option)", name);
        assertThat(builtin || !isReservedShortLetter(shortLetter), R"(Options::add("{}"): the short letter is used by a built-in option)",
                   name);
        assertThat(!m_kinds.contains(std::string{longName}), R"(Options::add("{}"): the option is already declared)", name);
        assertThat(shortLetter == '\0' || !m_shortLetters.contains(shortLetter),
                   R"(Options::add("{}"): the short letter is already used by another option)", name);

        m_description.add_options()(std::string{name}.c_str(), makeSemantic(kind), std::string{help}.c_str());
        m_kinds.emplace(std::string{longName}, kind);
        if (shortLetter != '\0') {
            m_shortLetters.insert(shortLetter);
        }
    }

    void freeze() noexcept
    {
        m_frozen = true;
    }

    Expected<void, ParseError> parse(int argc, const char* const* argv)
    {
        m_values.clear();
        try {
            po::variables_map parsed;
            po::store(po::parse_command_line(argc, argv, m_description), parsed);
            po::notify(parsed);
            for (const auto& [name, kind] : m_kinds) {
                if (const auto found = parsed.find(name); found != parsed.end() && !found->second.empty()) {
                    m_values.emplace(name, extract(kind, found->second));
                }
            }
        } catch (const std::exception& error) {
            m_values.clear();
            return Unexpected{ParseError{error.what()}};
        } catch (...) {
            m_values.clear();
            return Unexpected{ParseError{"unknown error while parsing the command line"}};
        }
        return {};
    }

    void printHelp(std::ostream& out) const
    {
        out << m_description;
    }

    [[nodiscard]] bool isSpecified(std::string_view name) const noexcept
    {
        try {
            return m_values.contains(std::string{name});
        } catch (...) {
            return false;
        }
    }

    OptionError lookup(std::string_view name, detail::OptionKind kind, const detail::OptionValue*& stored) const noexcept
    {
        stored = nullptr;
        try {
            const std::string key{name};
            const auto declared = m_kinds.find(key);
            if (declared == m_kinds.end()) {
                return OptionError::NotDeclared;
            }
            if (declared->second != kind) {
                return OptionError::WrongType;
            }
            const auto value = m_values.find(key);
            if (value == m_values.end()) {
                return OptionError::NotSpecified;
            }
            stored = &value->second;
            return OptionError::NotSpecified;
        } catch (...) {
            return OptionError::NotDeclared;
        }
    }

private:
    po::options_description m_description;
    std::map<std::string, detail::OptionKind, std::less<>> m_kinds;
    std::set<char> m_shortLetters;
    std::map<std::string, detail::OptionValue, std::less<>> m_values;
    bool m_frozen = false;
};

Options::Options()
    : m_impl(std::make_unique<Impl>())
{}

Options::~Options() = default;

void Options::declare(std::string_view name, std::string_view help, detail::OptionKind kind)
{
    m_impl->declare(name, help, kind, false);
}

void Options::declareBuiltin(std::string_view name, std::string_view help, detail::OptionKind kind)
{
    m_impl->declare(name, help, kind, true);
}

namespace detail {

struct BuiltinOptionAccess
{
    static void declare(Options& options, std::string_view name, std::string_view help, OptionKind kind)
    {
        options.declareBuiltin(name, help, kind);
    }
};

void declareBuiltinOption(Options& options, std::string_view name, std::string_view help, OptionKind kind)
{
    BuiltinOptionAccess::declare(options, name, help, kind);
}

} // namespace detail

void Options::freeze() noexcept
{
    m_impl->freeze();
}

Expected<void, ParseError> Options::parse(int argc, const char* const* argv)
{
    return m_impl->parse(argc, argv);
}

void Options::printHelp(std::ostream& out) const
{
    m_impl->printHelp(out);
}

bool Options::isSpecified(std::string_view name) const noexcept
{
    return m_impl->isSpecified(name);
}

OptionError Options::lookup(std::string_view name, detail::OptionKind kind, const detail::OptionValue*& stored) const noexcept
{
    return m_impl->lookup(name, kind, stored);
}

} // namespace as

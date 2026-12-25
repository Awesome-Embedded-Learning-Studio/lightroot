#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace lightroot {

/**
 * @file report.hpp
 * @brief The result of a rootfs validation, opaque to the JSON library.
 */

/**
 * @brief A validation report: all_pass plus one entry per check.
 *
 * The report is an opaque value. Callers read the summary fields, add their
 * own entries and serialize the whole report without a JSON library reaching
 * their headers.
 */
class ValidationReport {
public:
    /**
     * @brief Parses a report from JSON text.
     * @param [in] json_text The serialized report.
     * @throws std::invalid_argument When the text is not valid JSON.
     */
    explicit ValidationReport(std::string_view json_text);

    /**
     * @brief Releases the report.
     */
    ~ValidationReport();

    ValidationReport(const ValidationReport&) = delete;
    ValidationReport& operator=(const ValidationReport&) = delete;

    /**
     * @brief Takes the report from another value, which is left empty.
     * @param [in] other The value to take the report from.
     */
    ValidationReport(ValidationReport&& other) noexcept;

    /**
     * @brief Takes the report from another value and drops the held one.
     * @param [in] other The value to take the report from.
     * @return This value.
     */
    ValidationReport& operator=(ValidationReport&& other) noexcept;

    /**
     * @brief Tells whether every check passed.
     * @return True when all checks passed.
     */
    [[nodiscard]] bool allPass() const;

    /**
     * @brief Counts the recorded checks.
     * @return The number of checks.
     */
    [[nodiscard]] std::size_t checkCount() const;

    /**
     * @brief Lists the ids of the recorded checks in report order.
     * @return The check ids.
     */
    [[nodiscard]] std::vector<std::string> checkIds() const;

    /**
     * @brief Serializes the whole report.
     * @param [in] indent Spaces per nesting level, -1 for a single line.
     * @return The report as JSON text.
     */
    [[nodiscard]] std::string dump(int indent = -1) const;

    /**
     * @brief Serializes the check entries alone.
     * @return The checks as JSON text.
     */
    [[nodiscard]] std::string dumpChecks() const;

    /**
     * @brief Adds or replaces a text entry.
     * @param [in] key The entry name.
     * @param [in] value The entry text.
     */
    void set(std::string_view key, std::string_view value);

    /**
     * @brief Adds or replaces a number entry.
     * @param [in] key The entry name.
     * @param [in] value The entry number.
     */
    void set(std::string_view key, std::uintmax_t value);

    /**
     * @brief Compares two reports by content.
     * @param [in] other The report to compare with.
     * @return True when both reports carry the same entries.
     */
    [[nodiscard]] bool operator==(const ValidationReport& other) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace lightroot

#include "rootfs/report.hpp"

#include <nlohmann/json.hpp>

#include <stdexcept>
#include <utility>

namespace lightroot {

struct ValidationReport::Impl {
    nlohmann::json json;
};

ValidationReport::ValidationReport(std::string_view json_text) : impl_(std::make_unique<Impl>()) {
    try {
        impl_->json = nlohmann::json::parse(std::string(json_text));
    } catch (const nlohmann::json::parse_error& e) {
        throw std::invalid_argument(std::string("Malformed report: ") + e.what());
    }
}

ValidationReport::~ValidationReport() = default;

ValidationReport::ValidationReport(ValidationReport&& other) noexcept = default;

ValidationReport& ValidationReport::operator=(ValidationReport&& other) noexcept = default;

bool ValidationReport::allPass() const {
    return impl_->json.at("all_pass").get<bool>();
}

std::size_t ValidationReport::checkCount() const {
    return impl_->json.at("checks").size();
}

std::vector<std::string> ValidationReport::checkIds() const {
    std::vector<std::string> ids;
    for (const auto& check : impl_->json.at("checks")) {
        ids.push_back(check.at("id").get<std::string>());
    }
    return ids;
}

std::string ValidationReport::dump(int indent) const {
    return impl_->json.dump(indent);
}

std::string ValidationReport::dumpChecks() const {
    return impl_->json.at("checks").dump();
}

void ValidationReport::set(std::string_view key, std::string_view value) {
    impl_->json[std::string(key)] = std::string(value);
}

void ValidationReport::set(std::string_view key, std::uintmax_t value) {
    impl_->json[std::string(key)] = value;
}

bool ValidationReport::operator==(const ValidationReport& other) const {
    return impl_->json == other.impl_->json;
}

} // namespace lightroot

#include "desktop/common/log.hpp"

#include <glib.h>

#include <string>

namespace desktop::log {

namespace {

std::string g_domain = "stellar-desktop";

void emit(GLogLevelFlags level, const std::string& message) {
    g_log(g_domain.c_str(), level, "%s", message.c_str());
}

} // namespace

void init(const std::string& app_name) {
    g_domain = app_name.empty() ? "stellar-desktop" : app_name;
    g_set_prgname(g_domain.c_str());
    g_set_application_name("Stellar Desktop");
}

void info(const std::string& message) {
    emit(G_LOG_LEVEL_INFO, message);
}

void warning(const std::string& message) {
    emit(G_LOG_LEVEL_WARNING, message);
}

void error(const std::string& message) {
    emit(G_LOG_LEVEL_CRITICAL, message);
}

void debug(const std::string& message) {
    emit(G_LOG_LEVEL_DEBUG, message);
}

} // namespace desktop::log

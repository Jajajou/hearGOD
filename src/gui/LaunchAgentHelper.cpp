#include "hearGOD/launch_agent.h"
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <system_error>

namespace hearGOD {

namespace {

std::string xmlEscape(const std::string& input)
{
    std::string out;
    out.reserve(input.size());
    for (char c : input) {
        switch (c) {
            case '&':  out += "&amp;";  break;
            case '<':  out += "&lt;";   break;
            case '>':  out += "&gt;";   break;
            case '"':  out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            default:   out.push_back(c); break;
        }
    }
    return out;
}

} // namespace

std::filesystem::path launchAgentPlistPath(const std::filesystem::path& plistDir)
{
    return plistDir / kLaunchAgentPlistName;
}

std::string generateLaunchAgentPlist(const std::filesystem::path& execPath)
{
    std::ostringstream oss;
    oss << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
           "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        << "<plist version=\"1.0\">\n"
        << "<dict>\n"
        << "    <key>Label</key>\n"
        << "    <string>" << kLaunchAgentLabel << "</string>\n"
        << "    <key>ProgramArguments</key>\n"
        << "    <array>\n"
        << "        <string>" << xmlEscape(execPath.string()) << "</string>\n"
        << "    </array>\n"
        << "    <key>RunAtLoad</key>\n"
        << "    <true/>\n"
        << "    <key>KeepAlive</key>\n"
        << "    <false/>\n"
        << "</dict>\n"
        << "</plist>\n";
    return oss.str();
}

bool setLaunchAtLogin(bool enabled,
                      const std::filesystem::path& plistDir,
                      const std::filesystem::path& execPath)
{
    const auto plistFile = launchAgentPlistPath(plistDir);
    std::error_code ec;

    if (!enabled) {
        if (!std::filesystem::exists(plistFile, ec))
            return !ec;
        return std::filesystem::remove(plistFile, ec);
    }

    if (plistDir.empty() || execPath.empty())
        return false;

    std::filesystem::create_directories(plistDir, ec);
    if (ec)
        return false;

    std::ofstream ofs(plistFile, std::ios::out | std::ios::trunc);
    if (!ofs.is_open())
        return false;

    ofs << generateLaunchAgentPlist(execPath);
    ofs.flush();
    return ofs.good();
}

bool isLaunchAtLoginEnabled(const std::filesystem::path& plistDir)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(launchAgentPlistPath(plistDir), ec);
}

std::filesystem::path defaultLaunchAgentsDir()
{
    const char* home = std::getenv("HOME");
    std::filesystem::path base = home ? home : ".";
    return base / "Library" / "LaunchAgents";
}

} // namespace hearGOD

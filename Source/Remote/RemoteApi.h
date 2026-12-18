#pragma once

#include "Console/WingClient.h"
#include "Engine/RackProcessor.h"
#include "HttpServer.h"
#include <set>

namespace sr::remote
{
// The network remote: a web page any phone, iPad or laptop on the church network can open
// (http://<this Mac's address>:<port>) to watch and change the stream from anywhere on campus.
// Watching and listening are open to the network; changing anything needs the Lock PIN, and
// nothing can be changed while StreamRack is locked on the Mac. Off unless switched on.
class RemoteApi : private juce::Timer
{
public:
    struct Hooks
    {
        std::function<bool()> isLocked;
        std::function<void (bool record)> setRecording;
    };

    RemoteApi (RackProcessor&, wing::WingClient&, juce::PropertiesFile&, Hooks);
    ~RemoteApi() override;

    static constexpr int defaultPort = 8080;

    bool start (int port = defaultPort); // tries a few ports above if that one is taken
    void stop();
    bool isRunning() const { return server.isRunning(); }
    int getPort() const { return server.getPort(); }

    // Addresses to type into a browser, e.g. "http://192.168.1.20:8080".
    juce::StringArray getAddresses() const;

    // Message thread (exposed for the tests).
    HttpServer::Response handle (const HttpServer::Request&);

private:
    void timerCallback() override;
    juce::var buildState (bool canEdit);
    juce::var paramInfo (const juce::String& id);
    HttpServer::Response unlock (const juce::var& body);
    HttpServer::Response action (const juce::var& body);
    bool tokenValid (const HttpServer::Request&) const;

    RackProcessor& rack;
    wing::WingClient& wing;
    juce::PropertiesFile& settings;
    Hooks hooks;
    HttpServer server;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);

    std::set<juce::String> tokens;
    std::vector<juce::uint32> failedPins;
    float peakL = -100.0f, peakR = -100.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RemoteApi)
};
} // namespace sr::remote

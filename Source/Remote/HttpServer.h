#pragma once

#include <juce_core/juce_core.h>
#include <map>

namespace sr::remote
{
// A small HTTP/1.1 server for the network remote: one request per connection, answered on its
// own background thread. It's meant for a handful of phones on the church network, not the
// internet: no TLS, short requests, a size limit on what it will read.
class HttpServer : private juce::Thread
{
public:
    struct Request
    {
        juce::String method, path, query, body, clientAddress;
        std::map<juce::String, juce::String> headers; // names in lower case

        juce::String queryValue (const juce::String& name) const;
        juce::String header (const juce::String& name) const;
    };

    struct Response
    {
        int status = 200;
        juce::String contentType = "application/json";
        juce::MemoryBlock body;
        std::map<juce::String, juce::String> headers;

        static Response text (int status, const juce::String& contentType, const juce::String& body);
        static Response json (const juce::var&, int status = 200);
    };

    using Handler = std::function<Response (const Request&)>;

    HttpServer();
    ~HttpServer() override;

    // Listens on every network interface. Returns false if the port can't be opened.
    bool start (int port, Handler);
    void stop();
    bool isRunning() const { return isThreadRunning(); }
    int getPort() const { return port; }

    // Pulls a request apart (exposed for the tests). Returns false if it's not a complete request.
    static bool parse (const juce::String& head, Request&);

private:
    void run() override;
    void serve (juce::StreamingSocket&);

    juce::StreamingSocket listener;
    Handler handler;
    int port = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HttpServer)
};
} // namespace sr::remote

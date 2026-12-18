#include "HttpServer.h"

namespace sr::remote
{
namespace
{
    constexpr int maxHeadBytes = 16384, maxBodyBytes = 65536, readTimeoutMs = 3000;

    juce::String statusText (int status)
    {
        switch (status)
        {
            case 200: return "OK";
            case 204: return "No Content";
            case 400: return "Bad Request";
            case 403: return "Forbidden";
            case 404: return "Not Found";
            case 405: return "Method Not Allowed";
            case 413: return "Payload Too Large";
            case 429: return "Too Many Requests";
            case 503: return "Service Unavailable";
            default: return "Error";
        }
    }

    juce::String urlDecode (const juce::String& s)
    {
        return juce::URL::removeEscapeChars (s.replace ("+", " "));
    }

    bool writeAll (juce::StreamingSocket& socket, const void* data, int size)
    {
        const auto* p = static_cast<const char*> (data);
        while (size > 0)
        {
            if (socket.waitUntilReady (false, readTimeoutMs) != 1)
                return false;
            const int n = socket.write (p, size);
            if (n <= 0)
                return false;
            p += n;
            size -= n;
        }
        return true;
    }
} // namespace

juce::String HttpServer::Request::queryValue (const juce::String& name) const
{
    for (const auto& pair : juce::StringArray::fromTokens (query, "&", {}))
        if (pair.upToFirstOccurrenceOf ("=", false, false) == name)
            return urlDecode (pair.fromFirstOccurrenceOf ("=", false, false));
    return {};
}

juce::String HttpServer::Request::header (const juce::String& name) const
{
    const auto it = headers.find (name.toLowerCase());
    return it != headers.end() ? it->second : juce::String();
}

HttpServer::Response HttpServer::Response::text (int status, const juce::String& contentType, const juce::String& body)
{
    Response r;
    r.status = status;
    r.contentType = contentType;
    r.body.append (body.toRawUTF8(), body.getNumBytesAsUTF8());
    return r;
}

HttpServer::Response HttpServer::Response::json (const juce::var& v, int status)
{
    return text (status, "application/json", juce::JSON::toString (v, true));
}

HttpServer::HttpServer() : juce::Thread ("Remote HTTP") {}

HttpServer::~HttpServer()
{
    stop();
}

bool HttpServer::start (int newPort, Handler newHandler)
{
    stop();
    handler = std::move (newHandler);
    if (! listener.createListener (newPort))
        return false;
    port = listener.getBoundPort();
    startThread();
    return true;
}

void HttpServer::stop()
{
    signalThreadShouldExit();
    listener.close();
    stopThread (4000);
    port = 0;
}

bool HttpServer::parse (const juce::String& head, Request& request)
{
    auto lines = juce::StringArray::fromLines (head);
    lines.removeEmptyStrings();
    if (lines.isEmpty())
        return false;

    const auto parts = juce::StringArray::fromTokens (lines[0], " ", {});
    if (parts.size() < 3 || ! parts[2].startsWith ("HTTP/"))
        return false;
    request.method = parts[0].toUpperCase();
    const auto target = parts[1];
    request.path = urlDecode (target.upToFirstOccurrenceOf ("?", false, false));
    request.query = target.fromFirstOccurrenceOf ("?", false, false);
    if (! request.path.startsWith ("/"))
        return false;

    for (int i = 1; i < lines.size(); ++i)
        if (lines[i].containsChar (':'))
            request.headers[lines[i].upToFirstOccurrenceOf (":", false, false).trim().toLowerCase()]
                = lines[i].fromFirstOccurrenceOf (":", false, false).trim();
    return true;
}

void HttpServer::run()
{
    while (! threadShouldExit())
    {
        if (listener.waitUntilReady (true, 200) != 1)
            continue;
        std::unique_ptr<juce::StreamingSocket> client (listener.waitForNextConnection());
        if (client == nullptr || threadShouldExit())
            continue;
        serve (*client);
        client->close();
    }
}

void HttpServer::serve (juce::StreamingSocket& socket)
{
    // Read the head (up to the blank line), then the body by Content-Length.
    juce::MemoryBlock data;
    char chunk[4096];
    int headEnd = -1;
    const auto deadline = juce::Time::getMillisecondCounter() + (juce::uint32) readTimeoutMs;
    while (headEnd < 0)
    {
        if (data.getSize() > (size_t) maxHeadBytes || juce::Time::getMillisecondCounter() > deadline)
            return;
        if (socket.waitUntilReady (true, 100) != 1)
            continue;
        const int n = socket.read (chunk, (int) sizeof (chunk), false);
        if (n <= 0)
            return;
        data.append (chunk, (size_t) n);
        const auto* bytes = static_cast<const char*> (data.getData());
        for (size_t i = 3; i < data.getSize(); ++i)
            if (bytes[i - 3] == '\r' && bytes[i - 2] == '\n' && bytes[i - 1] == '\r' && bytes[i] == '\n')
            {
                headEnd = (int) i + 1;
                break;
            }
    }

    Request request;
    request.clientAddress = socket.getHostName();
    Response response;
    if (! parse (juce::String::fromUTF8 (static_cast<const char*> (data.getData()), headEnd), request))
    {
        response = Response::text (400, "text/plain", "Bad request");
    }
    else
    {
        const int length = request.header ("content-length").getIntValue();
        if (length < 0 || length > maxBodyBytes)
        {
            response = Response::text (413, "text/plain", "Too large");
        }
        else
        {
            while ((int) data.getSize() - headEnd < length && juce::Time::getMillisecondCounter() <= deadline)
            {
                if (socket.waitUntilReady (true, 100) != 1)
                    continue;
                const int n = socket.read (chunk, (int) sizeof (chunk), false);
                if (n <= 0)
                    return;
                data.append (chunk, (size_t) n);
            }
            if ((int) data.getSize() - headEnd < length)
                return;
            request.body = juce::String::fromUTF8 (static_cast<const char*> (data.getData()) + headEnd, length);
            response = handler != nullptr ? handler (request) : Response::text (503, "text/plain", "Not ready");
        }
    }

    juce::String head;
    head << "HTTP/1.1 " << response.status << " " << statusText (response.status) << "\r\n"
         << "Content-Type: " << response.contentType << "\r\n"
         << "Content-Length: " << (int) response.body.getSize() << "\r\n"
         << "Cache-Control: no-store\r\n"
         << "Connection: close\r\n";
    for (const auto& [name, value] : response.headers)
        head << name << ": " << value << "\r\n";
    head << "\r\n";
    if (writeAll (socket, head.toRawUTF8(), (int) head.getNumBytesAsUTF8()) && response.body.getSize() > 0)
        writeAll (socket, response.body.getData(), (int) response.body.getSize());
}
} // namespace sr::remote

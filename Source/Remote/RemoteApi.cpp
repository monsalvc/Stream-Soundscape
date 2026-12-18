#include "RemoteApi.h"
#include "Console/ChannelGroups.h"
#include "Engine/Params.h"
#include "Pin.h"
#include "RemotePage.h"

namespace sr::remote
{
namespace
{
    using Request = HttpServer::Request;
    using Response = HttpServer::Response;

    // StreamRack's own controls the remote may show and change (the busMode switch is not one).
    const char* const remoteParams[] = { "busSrc",  "busChannels", "busTrim",  "levOn",    "levTarget", "levRange",
                                         "levSpeed", "compOn",     "compThr",  "compRatio", "compAtk",  "compRel",
                                         "compMakeup", "limOn",    "ceiling",  "limRel",   "fader" };

    bool isRemoteParam (const juce::String& id)
    {
        for (auto* p : remoteParams)
            if (id == p)
                return true;
        return false;
    }

    juce::var error (const juce::String& message)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("error", message);
        return juce::var (o);
    }

    float round1 (float v) { return std::round (v * 10.0f) / 10.0f; }
    float dbOf (float peak) { return peak > 1.0e-5f ? round1 (juce::Decibels::gainToDecibels (peak)) : -100.0f; }
    float cleanDb (float db) { return db < -140.0f ? -144.0f : round1 (db); }

    juce::String statusName (wing::ConsoleState::Status s)
    {
        switch (s)
        {
            case wing::ConsoleState::Status::Connected: return "connected";
            case wing::ConsoleState::Status::Connecting: return "connecting";
            case wing::ConsoleState::Status::NoReply: return "noReply";
            case wing::ConsoleState::Status::Off: break;
        }
        return "off";
    }

    juce::var eqToVar (const wing::MixEq& eq)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("on", eq.on);
        o->setProperty ("known", eq.known);
        juce::Array<juce::var> bands;
        for (const auto& b : eq.bands)
            bands.add (juce::Array<juce::var> { round1 (b.gain), std::round (b.freq), std::round (b.q * 100.0f) / 100.0f });
        o->setProperty ("bands", bands);
        return juce::var (o);
    }
} // namespace

RemoteApi::RemoteApi (RackProcessor& r, wing::WingClient& w, juce::PropertiesFile& s, Hooks h)
    : rack (r), wing (w), settings (s), hooks (std::move (h))
{
}

RemoteApi::~RemoteApi()
{
    alive->store (false);
    stop();
}

bool RemoteApi::start (int port)
{
    // Requests arrive on the server's thread. Audio for Listen and the page itself are served
    // there; everything that reads or changes the app is handed to the message thread.
    auto flag = alive;
    auto handler = [this, flag] (const Request& request) -> Response
    {
        if (request.path == "/" || request.path == "/index.html")
        {
            auto page = Response::text (200, "text/html; charset=utf-8", remotePageHtml());
            return page;
        }
        if (request.path == "/api/listen")
        {
            juce::MemoryBlock audio;
            const auto next = rack.listen.read (request.queryValue ("from").getLargeIntValue(),
                                                request.queryValue ("dry") == "1", 1.0, audio);
            Response r;
            r.contentType = "application/octet-stream";
            r.body = std::move (audio);
            r.headers["X-Next"] = juce::String (next);
            r.headers["X-Rate"] = juce::String (rack.listen.getSendRate());
            return r;
        }
        if (! request.path.startsWith ("/api/"))
            return Response::text (404, "text/plain", "Not found");

        struct Pending
        {
            juce::WaitableEvent done;
            Response response;
        };
        auto pending = std::make_shared<Pending>();
        juce::MessageManager::callAsync ([this, flag, pending, request]
        {
            if (flag->load())
                pending->response = handle (request);
            pending->done.signal();
        });
        if (! pending->done.wait (2000))
            return Response::json (error ("StreamRack is busy"), 503);
        return pending->response;
    };

    for (int p = port; p < port + 10; ++p)
        if (server.start (p, handler))
        {
            startTimerHz (20);
            return true;
        }
    return false;
}

void RemoteApi::stop()
{
    stopTimer();
    server.stop();
}

juce::StringArray RemoteApi::getAddresses() const
{
    juce::StringArray result;
    for (const auto& ip : juce::IPAddress::getAllAddresses (false))
        if (ip != juce::IPAddress::local() && ! ip.toString().startsWith ("169.254."))
            result.add ("http://" + ip.toString() + ":" + juce::String (getPort()));
    return result;
}

void RemoteApi::timerCallback()
{
    // The meters fall back gently between polls, like the app's.
    auto decay = [] (float& held, std::atomic<float>& peak)
    {
        const auto db = dbOf (peak.exchange (0.0f));
        held = juce::jmax (db, held - 1.5f);
    };
    decay (peakL, rack.remotePeakL);
    decay (peakR, rack.remotePeakR);
}

bool RemoteApi::tokenValid (const Request& request) const
{
    const auto token = request.header ("x-streamrack-token");
    return token.isNotEmpty() && tokens.count (token + settings.getValue ("pinHash")) > 0;
}

Response RemoteApi::handle (const Request& request)
{
    JUCE_ASSERT_MESSAGE_THREAD
    const bool hasToken = tokenValid (request);
    if (request.path == "/api/state" && request.method == "GET")
        return Response::json (buildState (hasToken));

    if (request.method != "POST")
        return Response::json (error ("Use POST"), 405);

    const auto body = juce::JSON::parse (request.body);
    if (request.path == "/api/unlock")
        return unlock (body);
    if (request.path == "/api/action")
    {
        if (! hasToken)
            return Response::json (error ("Enter the PIN to make changes"), 403);
        return action (body);
    }
    return Response::json (error ("Not found"), 404);
}

Response RemoteApi::unlock (const juce::var& body)
{
    const auto hash = settings.getValue ("pinHash");
    if (hash.isEmpty())
        return Response::json (error ("Set a Lock PIN in StreamRack on the Mac first"), 403);

    // A few tries a minute, so a PIN can't be guessed by brute force.
    const auto now = juce::Time::getMillisecondCounter();
    failedPins.erase (std::remove_if (failedPins.begin(), failedPins.end(), [now] (auto t) { return now - t > 60000; }),
                      failedPins.end());
    if (failedPins.size() >= 5)
        return Response::json (error ("Too many tries. Wait a minute."), 429);

    if (hashPin (body.getProperty ("pin", {}).toString().trim()) != hash)
    {
        failedPins.push_back (now);
        return Response::json (error ("Wrong PIN"), 403);
    }

    const auto token = juce::String::toHexString (juce::Random::getSystemRandom().nextInt64())
                       + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64());
    if (tokens.size() > 64)
        tokens.clear();
    tokens.insert (token + hash); // a new PIN on the Mac signs every device out
    auto* o = new juce::DynamicObject();
    o->setProperty ("token", token);
    return Response::json (juce::var (o));
}

juce::var RemoteApi::paramInfo (const juce::String& id)
{
    auto* param = dynamic_cast<juce::RangedAudioParameter*> (rack.state.getParameter (masterId (id.toRawUTF8())));
    if (param == nullptr)
        return {};
    auto* o = new juce::DynamicObject();
    const auto range = param->getNormalisableRange();
    const auto normalised = param->getValue();
    o->setProperty ("v", range.convertFrom0to1 (normalised));
    o->setProperty ("n", normalised);
    o->setProperty ("min", range.start);
    o->setProperty ("max", range.end);
    o->setProperty ("text", param->getCurrentValueAsText());
    o->setProperty ("name", param->getName (40));
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (param))
    {
        o->setProperty ("kind", "choice");
        juce::Array<juce::var> choices;
        for (int i = 0; i < choice->choices.size(); ++i)
        {
            auto label = choice->choices[i];
            if (id == "busSrc")
                if (const auto pairName = rack.getPairName (i); pairName.isNotEmpty())
                    label << "  " << pairName;
            choices.add (label);
        }
        o->setProperty ("choices", choices);
        o->setProperty ("v", choice->getIndex());
    }
    else if (dynamic_cast<juce::AudioParameterBool*> (param) != nullptr)
    {
        o->setProperty ("kind", "bool");
        o->setProperty ("v", normalised >= 0.5f);
    }
    else
    {
        o->setProperty ("kind", "float");
    }
    return juce::var (o);
}

juce::var RemoteApi::buildState (bool hasToken)
{
    const bool locked = hooks.isLocked != nullptr && hooks.isLocked();
    const bool pinSet = settings.getValue ("pinHash").isNotEmpty();

    auto* app = new juce::DynamicObject();
    app->setProperty ("locked", locked);
    app->setProperty ("pinSet", pinSet);
    app->setProperty ("signedIn", hasToken);
    app->setProperty ("canEdit", hasToken && ! locked);
    app->setProperty ("canRecord", hasToken); // like volunteers on the Mac, the PIN holder can record when locked
    app->setProperty ("recording", rack.recorder.isRecording());
    app->setProperty ("seconds", (int) rack.recorder.getSecondsRecorded());

    auto* meters = new juce::DynamicObject();
    meters->setProperty ("momentary", round1 (rack.loudness.momentary.load()));
    meters->setProperty ("shortTerm", round1 (rack.loudness.shortTerm.load()));
    meters->setProperty ("integrated", round1 (rack.loudness.integrated.load()));
    meters->setProperty ("peakL", peakL);
    meters->setProperty ("peakR", peakR);
    meters->setProperty ("leveler", round1 (rack.levelerGainDb.load()));
    meters->setProperty ("comp", round1 (rack.busCompReductionDb.load()));
    meters->setProperty ("limiter", round1 (rack.limiterReductionDb.load()));

    auto* params = new juce::DynamicObject();
    for (auto* id : remoteParams)
        params->setProperty (id, paramInfo (id));

    juce::Array<juce::var> inserts;
    for (int i = 0; i < numMasterSlots; ++i)
    {
        auto& slot = rack.getMasterSlot (i);
        auto* o = new juce::DynamicObject();
        o->setProperty ("name", slot.getPluginName());
        o->setProperty ("loaded", slot.hasPlugin());
        o->setProperty ("on", ! slot.bypassed.load());
        inserts.add (juce::var (o));
    }

    const auto console = wing.getState();
    auto* w = new juce::DynamicObject();
    w->setProperty ("status", statusName (console.status));
    w->setProperty ("console", console.consoleName);
    w->setProperty ("target", console.target.label());
    const auto& mix = console.target.kind == wing::Target::Kind::Bus ? console.buses[(size_t) (console.target.index - 1)]
                                                                      : console.mains[(size_t) (console.target.index - 1)];
    w->setProperty ("name", mix.name);
    w->setProperty ("fader", cleanDb (mix.fader));
    w->setProperty ("mute", mix.mute);
    w->setProperty ("meter", cleanDb (juce::jmax (mix.outL, mix.outR)));
    w->setProperty ("eq", eqToVar (mix.eq));
    juce::Array<juce::var> sources;
    if (console.status == wing::ConsoleState::Status::Connected)
        for (int i = 0; i < wing::numSources; ++i)
        {
            const auto& s = console.sources[(size_t) i];
            if (! s.known || (s.name.isEmpty() && ! s.sendOn))
                continue;
            auto* o = new juce::DynamicObject();
            o->setProperty ("i", i);
            o->setProperty ("label", i < wing::numChannels ? "CH " + juce::String (i + 1) : "AUX " + juce::String (i - wing::numChannels + 1));
            o->setProperty ("name", s.name);
            o->setProperty ("colour", s.colour);
            o->setProperty ("send", cleanDb (s.sendLevel));
            o->setProperty ("on", s.sendOn);
            o->setProperty ("mode", s.sendMode);
            o->setProperty ("mute", s.mute);
            o->setProperty ("feeds", s.feedsTarget());
            o->setProperty ("meter", cleanDb (s.inputDb()));
            sources.add (juce::var (o));
        }
    w->setProperty ("sources", sources);
    juce::Array<juce::var> groups;
    for (const auto& g : wing::ChannelGroups::fromString (settings.getValue ("wingGroups")).groups)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("name", g.name);
        juce::Array<juce::var> members;
        for (int m : g.members)
            members.add (m);
        o->setProperty ("members", members);
        groups.add (juce::var (o));
    }
    w->setProperty ("groups", groups);

    auto* root = new juce::DynamicObject();
    root->setProperty ("app", juce::var (app));
    root->setProperty ("meters", juce::var (meters));
    root->setProperty ("params", juce::var (params));
    root->setProperty ("inserts", inserts);
    root->setProperty ("wing", juce::var (w));
    return juce::var (root);
}

Response RemoteApi::action (const juce::var& body)
{
    const auto type = body.getProperty ("type", {}).toString();
    const bool locked = hooks.isLocked != nullptr && hooks.isLocked();

    if (type == "record")
    {
        if (hooks.setRecording != nullptr)
            hooks.setRecording ((bool) body.getProperty ("on", false));
        return Response::json (buildState (true));
    }
    if (locked)
        return Response::json (error ("StreamRack is locked on the Mac"), 403);

    const auto number = [&body] (const char* name) { return (float) (double) body.getProperty (name, 0.0); };
    const bool connected = wing.getState().status == wing::ConsoleState::Status::Connected;

    if (type == "param")
    {
        const auto id = body.getProperty ("id", {}).toString();
        auto* param = isRemoteParam (id) ? rack.state.getParameter (masterId (id.toRawUTF8())) : nullptr;
        if (param == nullptr)
            return Response::json (error ("Unknown control"), 400);
        float normalised = body.hasProperty ("n") ? number ("n") : param->convertTo0to1 (number ("v"));
        if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (param); choice != nullptr && ! body.hasProperty ("n"))
            normalised = choice->convertTo0to1 ((float) juce::jlimit (0, choice->choices.size() - 1, (int) number ("v")));
        param->beginChangeGesture();
        param->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, normalised));
        param->endChangeGesture();
    }
    else if (type == "insert")
    {
        const int i = (int) body.getProperty ("i", -1);
        if (! juce::isPositiveAndBelow (i, numMasterSlots))
            return Response::json (error ("Unknown insert"), 400);
        rack.getMasterSlot (i).bypassed = ! (bool) body.getProperty ("on", true);
    }
    else if (type == "send" || type == "sendOn" || type == "busFader" || type == "busMute" || type == "eqOn" || type == "eqBand")
    {
        if (! connected)
            return Response::json (error ("The WING isn't connected"), 409);
        if (type == "send" || type == "sendOn")
        {
            const int source = (int) body.getProperty ("i", -1);
            if (! juce::isPositiveAndBelow (source, wing::numSources))
                return Response::json (error ("Unknown channel"), 400);
            if (type == "send")
                wing.setSendLevel (source, juce::jlimit (wing::minusInf, 10.0f, number ("db")));
            else
                wing.setSendOn (source, (bool) body.getProperty ("on", false));
        }
        else if (type == "busFader")
            wing.setTargetFader (juce::jlimit (wing::minusInf, 10.0f, number ("db")));
        else if (type == "busMute")
            wing.setTargetMute ((bool) body.getProperty ("mute", false));
        else if (type == "eqOn")
            wing.setTargetEqOn ((bool) body.getProperty ("on", false));
        else
        {
            const int band = (int) body.getProperty ("band", -1);
            if (! juce::isPositiveAndBelow (band, wing::numEqBands))
                return Response::json (error ("Unknown band"), 400);
            wing.setTargetEqBand (band, { number ("g"), number ("f"), number ("q") });
        }
    }
    else
    {
        return Response::json (error ("Unknown action"), 400);
    }
    return Response::json (buildState (true));
}
} // namespace sr::remote

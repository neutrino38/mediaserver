#include "speech/speechconfig.h"

#include "configfile.h"

namespace
{

void ReadAddress(ConfigSection& section, const char* key, IPAddress& out)
{
	std::string text;
	section.String(key, text, false);
	if (text.empty())
		return;
	out = IPAddress::Parse(text);
	if (!out.IsSet())
		section.Fail(key, "'" + section.Name(key) + "' must be an IP address literal");
}

bool IsToken(const std::string& text)
{
	for (char c : text)
		if (!isalnum((unsigned char)c) && c != '.' && c != '_' && c != '-')
			return false;
	return !text.empty();
}

bool IsLang(const std::string& text)
{
	if (text.size() < 2 || text.size() > 3)
		return false;
	for (char c : text)
		if (c < 'a' || c > 'z')
			return false;
	return true;
}

void ReadControl(ConfigSection& root, SpeechConfig& config)
{
	ConfigSection control = root.Section("control");
	ReadAddress(control, "listen", config.controlListen);
	if (!config.controlListen.IsV4())
		control.Fail("listen", "'control.listen' must be an IPv4 address: the control port does not serve IPv6");
	control.Int("port", config.controlPort, 1, 65535);
	std::vector<std::string> allow;
	control.StringList("allow", allow);
	if (allow.empty())
		control.Fail("allow", "'control.allow' must be a non-empty list: an open control port issues tokens to anyone");
	for (const std::string& entry : allow)
	{
		std::string error;
		if (!config.controlAllow.Add(entry, error))
			control.Fail("allow", "'control.allow': " + error);
	}
	if (config.controlAllow.HasIPv6())
		control.Fail("allow", "'control.allow' holds an IPv6 entry, which can never match: the control port is IPv4 only");
	control.RejectUnknown();
}

void ReadVoices(ConfigSection& root, SpeechConfig& config)
{
	for (ConfigSection& entry : root.Tables("voices"))
	{
		SpeechConfig::Voice voice;
		entry.String("alias", voice.alias, false);
		entry.String("lang", voice.lang, false);
		entry.String("voice_id", voice.voiceId, false);
		// An old JSON name is a typo to report, not a missing key.
		entry.RejectUnknown();
		if (!IsToken(voice.alias))
			entry.Fail("alias", "'voices.alias' must be made of [A-Za-z0-9._-]");
		if (!IsLang(voice.lang))
			entry.Fail("lang", "'voices.lang' must be a short language code such as 'fr'");
		if (voice.voiceId.empty())
			entry.Fail("voice_id", "'voices.voice_id' is mandatory");
		if (config.FindVoice(voice.alias))
			entry.Fail("alias", "voice alias '" + voice.alias + "' is declared twice");
		config.voices.push_back(voice);
	}
}

void Read(ConfigSection root, SpeechConfig& config)
{
	ReadControl(root, config);

	ConfigSection streaming = root.Section("streaming");
	ReadAddress(streaming, "listen", config.streamingListen);
	streaming.Int("port", config.streamingPort, 1, 65535);
	streaming.Bool("secure", config.streamingSecure);
	streaming.String("cert", config.streamingCert, false);
	streaming.String("key", config.streamingKey, false);
	if (config.streamingPort == config.controlPort)
		streaming.Fail("port", "'control.port' and 'streaming.port' must differ");
	streaming.RejectUnknown();

	ConfigSection mistral = root.Section("mistral");
	mistral.String("url", config.mistralUrl, false);
	mistral.Int("workers", config.mistralWorkers, 1, 64);
	mistral.Int("probe_secs", config.mistralProbeSecs, 0, 3600);
	mistral.String("key_file", config.mistralKeyFile, false);
	if (config.mistralUrl.rfind("https://", 0) != 0 && config.mistralUrl.rfind("http://", 0) != 0)
		mistral.Fail("url", "'mistral.url' must start with https:// or http://");
	mistral.RejectUnknown();

	ConfigSection limits = root.Section("limits");
	ConfigSection max = limits.Section("max_sessions");
	for (int i = 0; i < SpeechFunctionCount; ++i)
		max.Int(SpeechFunctionName((SpeechFunction)i), config.maxSessions[i], 0, 100000);
	max.RejectUnknown();
	limits.Int("idle_secs", config.idleSecs, 1, 86400);
	limits.Int("max_session_secs", config.maxSessionSecs, 1, 86400);
	limits.RejectUnknown();

	ReadVoices(root, config);

	ConfigSection tts = root.Section("tts");
	tts.String("model", config.ttsModel, false);
	tts.Int("phrase_silence_ms", config.ttsPhraseSilenceMs, 0, 60000);
	tts.RejectUnknown();

	ConfigSection asr = root.Section("asr");
	asr.String("model", config.asrModel, false);
	asr.Bool("vad", config.asrVad);
	asr.Int("silence_ms", config.asrSilenceMs, 0, 60000);
	// Mistral closes a silent session after about 60 s (SPEC §4.2).
	asr.Int("pause_close_secs", config.asrPauseCloseSecs, 1, 55);
	asr.RejectUnknown();

	ConfigSection comp = root.Section("comp");
	comp.String("model", config.compModel, false);
	comp.RejectUnknown();

	ConfigSection pred = root.Section("pred");
	pred.String("model", config.predModel, false);
	pred.RejectUnknown();

	root.RejectUnknown();
}

}

std::shared_ptr<const SpeechConfig> SpeechConfig::Parse(const std::string& text, std::string& error, const std::string& file)
{
	auto config = std::make_shared<SpeechConfig>();
	try
	{
		Read(ConfigFile(file, text).Root(), *config);
	}
	catch (const ConfigError& e)
	{
		error = e.message;
		return nullptr;
	}
	return config;
}

std::shared_ptr<const SpeechConfig> SpeechConfig::Load(const std::string& path, std::string& error)
{
	std::string text;
	if (!ConfigFile::ReadText(path, text, error))
		return nullptr;
	return Parse(text, error, path);
}

const SpeechConfig::Voice* SpeechConfig::FindVoice(const std::string& alias) const
{
	for (const Voice& voice : voices)
		if (voice.alias == alias)
			return &voice;
	return nullptr;
}

const SpeechConfig::Voice* SpeechConfig::DefaultVoice(const std::string& lang) const
{
	for (const Voice& voice : voices)
		if (voice.lang == lang)
			return &voice;
	return nullptr;
}

bool SpeechConfig::NeedsRestartToApply(const SpeechConfig& next) const
{
	return controlListen != next.controlListen
		|| controlPort != next.controlPort
		|| streamingListen != next.streamingListen
		|| streamingPort != next.streamingPort
		|| streamingSecure != next.streamingSecure
		|| streamingCert != next.streamingCert
		|| streamingKey != next.streamingKey
		|| mistralUrl != next.mistralUrl
		|| mistralWorkers != next.mistralWorkers
		|| mistralProbeSecs != next.mistralProbeSecs
		|| mistralKeyFile != next.mistralKeyFile;
}

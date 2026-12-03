/**
 * test_speech_config.cpp — speech-server.toml (SPEC §8.2, CONFIG-TOML §4): defaults,
 * strictness, positions, and the IPv4-only control port.
 */
#include <gtest/gtest.h>

#include <cstdio>
#include <string>
#include "speech/speechconfig.h"

namespace
{

const std::string Minimal = "[control]\nallow = [\"10.0.0.0/8\"]\n";

std::shared_ptr<const SpeechConfig> Parse(const std::string& text, std::string& error)
{
	return SpeechConfig::Parse(text, error, "s.toml");
}

void ExpectRejected(const std::string& text, const std::string& expectedInError)
{
	std::string error;
	EXPECT_FALSE(Parse(text, error)) << text;
	EXPECT_NE(std::string::npos, error.find(expectedInError)) << "error was: " << error;
}

}

TEST(SpeechConfig, AMinimalFileTakesEveryDefault)
{
	std::string error;
	auto config = Parse(Minimal, error);
	ASSERT_TRUE(config) << error;

	EXPECT_EQ("0.0.0.0", config->controlListen.ToString());
	EXPECT_EQ(9200, config->controlPort);
	EXPECT_EQ("::", config->streamingListen.ToString());
	EXPECT_EQ(9201, config->streamingPort);
	EXPECT_FALSE(config->streamingSecure);
	EXPECT_EQ("https://api.mistral.ai", config->mistralUrl);
	EXPECT_EQ(10, config->mistralWorkers);
	EXPECT_EQ(20, config->maxSessions[(int)SpeechFunction::Asr]);
	EXPECT_EQ(20, config->maxSessions[(int)SpeechFunction::Tts]);
	EXPECT_EQ(20, config->maxSessions[(int)SpeechFunction::Comp]);
	EXPECT_EQ(0, config->maxSessions[(int)SpeechFunction::Pred]) << "pred is off until the operator turns it on";
	EXPECT_EQ(60, config->idleSecs);
	EXPECT_EQ(3600, config->maxSessionSecs);
	EXPECT_TRUE(config->voices.empty());
	EXPECT_EQ(1500, config->ttsPhraseSilenceMs);
	EXPECT_EQ("voxtral-mini-tts-3-0", config->ttsModel);
	EXPECT_EQ(30, config->asrPauseCloseSecs);
	EXPECT_EQ("voxtral-mini-transcribe-realtime-3-0", config->asrModel);
	EXPECT_EQ("mistral-small-latest", config->compModel);
	EXPECT_EQ("mistral-small-latest", config->predModel);
	EXPECT_EQ("/run/speech-server/api.key", config->mistralKeyFile);
	EXPECT_EQ(30, config->mistralProbeSecs);
}

TEST(SpeechConfig, TheSpecExampleIsAccepted)
{
	std::string error;
	auto config = Parse(R"(
[control]
listen = "192.0.2.1"
port = 9300
allow = ["10.0.0.0/8", "192.0.2.7"]

[streaming]
listen = "2001:db8::1"
port = 9301
secure = true
cert = "/c"
key = "/k"

[mistral]
url = "http://127.0.0.1:8080"
workers = 2
probe_secs = 0
key_file = "/etc/mediaserver/k"

[limits]
max_sessions = { asr = 5, tts = 6, comp = 7, pred = 8 }
idle_secs = 10
max_session_secs = 100

[[voices]]
alias = "fr-homme"
lang = "fr"
voice_id = "abc"

[[voices]]
alias = "en-femme"
lang = "en"
voice_id = "def"

[tts]
phrase_silence_ms = 1000

[asr]
model = "voxtral-next"
vad = true
silence_ms = 900
pause_close_secs = 20

[comp]
model = "ministral-3b-latest"

[pred]
model = "mistral-medium-latest"
)", error);
	ASSERT_TRUE(config) << error;

	EXPECT_EQ(9300, config->controlPort);
	EXPECT_TRUE(config->controlAllow.Allows(IPAddress::Parse("192.0.2.7")));
	EXPECT_EQ("2001:db8::1", config->streamingListen.ToString());
	EXPECT_TRUE(config->streamingSecure);
	EXPECT_EQ("/c", config->streamingCert);
	EXPECT_EQ(2, config->mistralWorkers);
	EXPECT_EQ(0, config->mistralProbeSecs);
	EXPECT_EQ("/etc/mediaserver/k", config->mistralKeyFile);
	EXPECT_EQ(7, config->maxSessions[(int)SpeechFunction::Comp]);
	EXPECT_EQ(8, config->maxSessions[(int)SpeechFunction::Pred]);
	EXPECT_EQ(10, config->idleSecs);
	EXPECT_EQ(100, config->maxSessionSecs);
	ASSERT_EQ(2u, config->voices.size());
	EXPECT_EQ("abc", config->FindVoice("fr-homme")->voiceId);
	EXPECT_EQ("fr-homme", config->DefaultVoice("fr")->alias);
	EXPECT_EQ("en-femme", config->DefaultVoice("en")->alias);
	EXPECT_EQ(nullptr, config->DefaultVoice("de"));
	EXPECT_EQ(1000, config->ttsPhraseSilenceMs);
	EXPECT_TRUE(config->asrVad);
	EXPECT_EQ(900, config->asrSilenceMs);
	EXPECT_EQ(20, config->asrPauseCloseSecs);
	EXPECT_EQ("voxtral-next", config->asrModel);
	EXPECT_EQ("ministral-3b-latest", config->compModel);
	EXPECT_EQ("mistral-medium-latest", config->predModel);
}

TEST(SpeechConfig, TheShippedExampleIsAccepted)
{
	std::string error;
	auto config = SpeechConfig::Load(SPEECH_SERVER_TOML_EXAMPLE, error);
	ASSERT_TRUE(config) << error;
	EXPECT_EQ(9200, config->controlPort);
	EXPECT_EQ(0, config->maxSessions[(int)SpeechFunction::Pred]);
	ASSERT_EQ(1u, config->voices.size());
	EXPECT_EQ("en_paul_neutral", config->voices[0].voiceId);
}

TEST(SpeechConfig, AnUnknownKeyIsAnErrorWithItsPosition)
{
	ExpectRejected(Minimal + "[limit]\n", "s.toml:3:2: unknown section 'limit'");
	ExpectRejected("[control]\nallow = [\"10.0.0.0/8\"]\nprot = 1\n", "s.toml:3:1: unknown key 'control.prot'");
	ExpectRejected(Minimal + "[limits]\nmax_sessions = { stt = 1 }\n", "unknown key 'limits.max_sessions.stt'");
	ExpectRejected(Minimal + "[pred]\ndebounce_ms = 500\n", "unknown key 'pred.debounce_ms'");
	ExpectRejected(Minimal + "[[voices]]\nalias = \"a\"\nlang = \"fr\"\nvoiceId = \"x\"\n", "s.toml:6:1: unknown key 'voices.voiceId'");
}

TEST(SpeechConfig, TheJsonNamesAreGone)
{
	ExpectRejected(Minimal + "[limits]\nidleSecs = 5\n", "unknown key 'limits.idleSecs'");
	ExpectRejected(Minimal + "[tts]\nphraseSilenceMs = 5\n", "unknown key 'tts.phraseSilenceMs'");
}

TEST(SpeechConfig, TheAllowListIsMandatoryAndNotEmpty)
{
	ExpectRejected("", "control.allow");
	ExpectRejected("[control]\n", "control.allow");
	ExpectRejected("[control]\nallow = []\n", "s.toml:2:9: 'control.allow' must be a non-empty list");
	ExpectRejected("[control]\nallow = [\"10.0.0.0/33\"]\n", "prefix length");
	ExpectRejected("[control]\nallow = [\"example.com\"]\n", "not an IP address");
	ExpectRejected("[control]\nallow = [\"10.0.0.1\", 7]\n", "s.toml:2:22: 'control.allow' must be an array of non-empty strings");
}

TEST(SpeechConfig, TheControlPortIsIPv4Only)
{
	ExpectRejected("[control]\nallow = [\"2001:db8::/32\"]\n", "IPv4 only");
	ExpectRejected("[control]\nlisten = \"::\"\nallow = [\"10.0.0.0/8\"]\n", "s.toml:2:10: 'control.listen' must be an IPv4 address");
}

TEST(SpeechConfig, TypesAndBoundsAreChecked)
{
	ExpectRejected(Minimal + "port = \"9200\"\n", "s.toml:3:8: 'control.port' must be an integer from 1 to 65535");
	ExpectRejected(Minimal + "port = 70000\n", "control.port");
	ExpectRejected(Minimal + "[streaming]\nsecure = 1\n", "'streaming.secure' must be true or false");
	ExpectRejected(Minimal + "[streaming]\nlisten = \"localhost\"\n", "'streaming.listen' must be an IP address literal");
	ExpectRejected(Minimal + "[asr]\npause_close_secs = 60\n", "asr.pause_close_secs");
	ExpectRejected(Minimal + "[mistral]\nurl = \"ftp://x\"\n", "s.toml:4:7: 'mistral.url' must start with");
	ExpectRejected(Minimal + "[mistral]\nkey_file = \"\"\n", "'mistral.key_file' must be a non-empty string");
	ExpectRejected(Minimal + "port = 9201\n", "must differ");
	ExpectRejected("limits = 3\n" + Minimal, "'limits' must be a section");
}

TEST(SpeechConfig, VoicesAreChecked)
{
	ExpectRejected(Minimal + "[[voices]]\nalias = \"a\"\nlang = \"french\"\nvoice_id = \"x\"\n", "s.toml:5:8: 'voices.lang'");
	ExpectRejected(Minimal + "[[voices]]\nalias = \"a b\"\nlang = \"fr\"\nvoice_id = \"x\"\n", "'voices.alias'");
	ExpectRejected(Minimal + "[[voices]]\nalias = \"a\"\nlang = \"fr\"\n", "s.toml:3:1: 'voices.voice_id' is mandatory");
	ExpectRejected(Minimal + "[[voices]]\nalias = \"a\"\nlang = \"fr\"\nvoice_id = \"x\"\n"
			 "[[voices]]\nalias = \"a\"\nlang = \"en\"\nvoice_id = \"y\"\n", "s.toml:8:9: voice alias 'a' is declared twice");
	ExpectRejected("voices = 1\n" + Minimal, "'voices' must be an array of tables");
	ExpectRejected("voices = [1]\n" + Minimal, "'voices' must be an array of tables");
}

TEST(SpeechConfig, InvalidTomlIsAnErrorWithItsPosition)
{
	std::string error;
	EXPECT_FALSE(Parse("[control\n", error));
	EXPECT_EQ(0u, error.find("s.toml:1:")) << error;
	EXPECT_FALSE(Parse("{\"control\": {}}", error)) << "JSON is not TOML";
}

TEST(SpeechConfig, AMissingFileIsAnError)
{
	std::string error;
	EXPECT_FALSE(SpeechConfig::Load("/nonexistent/speech-server.toml", error));
	EXPECT_NE(std::string::npos, error.find("/nonexistent/speech-server.toml: cannot read")) << error;
}

TEST(SpeechConfig, OnlyPortsAddressesTlsAndMistralNeedARestart)
{
	std::string error;
	auto base = Parse(Minimal, error);
	auto voices = Parse("[control]\nallow = [\"10.0.0.0/8\", \"192.0.2.0/24\"]\n"
			    "[limits]\nidle_secs = 5\nmax_sessions = { pred = 3 }\n[pred]\nmodel = \"m\"\n"
			    "[[voices]]\nalias = \"a\"\nlang = \"fr\"\nvoice_id = \"x\"\n", error);
	auto port = Parse(Minimal + "[streaming]\nport = 9500\n", error);
	auto mistral = Parse(Minimal + "[mistral]\nworkers = 8\n", error);
	auto key = Parse(Minimal + "[mistral]\nkey_file = \"/k\"\n", error);
	ASSERT_TRUE(base && voices && port && mistral && key) << error;

	EXPECT_FALSE(base->NeedsRestartToApply(*voices));
	EXPECT_TRUE(base->NeedsRestartToApply(*port));
	EXPECT_TRUE(base->NeedsRestartToApply(*mistral));
	EXPECT_TRUE(base->NeedsRestartToApply(*key)) << "the key is read at startup only";
}

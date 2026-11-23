/**
 * test_speech_pred_reference.cpp — the pred prompt against the real Mistral,
 * on the probe dialogs (docs/conception/TEXT-PREDICTION/SPEC.md §10.2). Out of
 * `make check`: it needs the network and a key. Run it by hand before any
 * change of prompt or model:
 *
 *   MISTRAL_API_KEY_FILE=~/.config/mistral/api.key make -C mcu check-speech-pred
 *
 * PRED_MODEL picks another model.
 */
#include <gtest/gtest.h>

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <nlohmann/json.hpp>
#include "speech/mistralchat.h"
#include "speech/predfilter.h"
#include "speech/predsession.h"
#include "speech/speechconfig.h"

using json = nlohmann::json;

namespace
{

// Share of the messages whose first word is suggested, in percent. The runs
// that fixed it gave 59 to 65 % (TEXT-PREDICTION SPEC §10.2).
constexpr int Threshold = 50;

// The first word, without case nor the punctuation that ends it.
std::string FirstWord(const std::string& text)
{
	std::string word = text.substr(0, text.find(' '));
	while (!word.empty() && strchr(",.;:!?", word.back()))
		word.pop_back();
	for (char& c : word)
		c = tolower((unsigned char)c);
	return word;
}

}

TEST(DISABLED_SpeechPredReference, TheFirstWordOfEachMessage)
{
	const char* keyFile = getenv("MISTRAL_API_KEY_FILE");
	if (!keyFile)
		GTEST_SKIP() << "MISTRAL_API_KEY_FILE is not set";
	std::ifstream keyStream(keyFile);
	std::string key;
	std::getline(keyStream, key);
	ASSERT_FALSE(key.empty()) << "cannot read " << keyFile;

	const char* model = getenv("PRED_MODEL");
	std::ifstream corpusFile(std::string(SPEECH_FIXTURES_DIR) + "/pred/dialogs.json");
	std::stringstream raw;
	raw << corpusFile.rdbuf();
	const json corpus = json::parse(raw.str());

	int asked = 0, passed = 0, tokens = 0;
	for (const json& scenario : corpus["scenarios"])
	{
		const json& turns = scenario["turns"];
		for (size_t i = 0; i < turns.size(); ++i)
		{
			if (turns[i]["from"] != "me")
				continue;
			json dialog = json::array();
			for (size_t j = i < 2 ? 0 : i - 2; j < i; ++j)
				dialog.push_back(turns[j]);

			const std::string expected = turns[i]["text"];
			const MistralChat::Result result = MistralChat::Complete({
				"https://api.mistral.ai", key, model ? model : SpeechConfig().predModel, PredSession::Prompt(),
				PredSession::ModelInput(corpus["lang"], dialog, "")});
			ASSERT_EQ("", result.error) << expected;
			tokens += result.tokens;

			const PredFilter::Result filtered = PredFilter::Apply("", result.content);
			EXPECT_TRUE(filtered.valid) << result.content;
			bool ok = false;
			for (const std::string& suggestion : filtered.suggestions)
				ok = ok || FirstWord(suggestion) == FirstWord(expected);
			++asked;
			passed += ok;
			if (!ok)
				std::cout << "  missed: " << expected << " <- " << json(filtered.suggestions).dump() << std::endl;
		}
	}
	std::cout << passed << "/" << asked << " first words suggested, " << (asked ? tokens/asked : 0) << " tokens per request" << std::endl;
	EXPECT_GE(passed * 100, Threshold * asked);
}

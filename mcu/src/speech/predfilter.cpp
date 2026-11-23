#include "speech/predfilter.h"

#include <algorithm>
#include <set>
#include <nlohmann/json.hpp>

using json = nlohmann::json;

namespace
{

const char* const Blanks = " \t\r\n";
// What ends a word: after it, the next word is a new one.
const char* const EndMarks = ",.;:!?";

size_t CharLength(unsigned char lead)
{
	if (lead >= 0xF0) return 4;
	if (lead >= 0xE0) return 3;
	if (lead >= 0xC0) return 2;
	return 1;
}

size_t WordStart(const std::string& text)
{
	const size_t blank = text.find_last_of(Blanks);
	return blank == std::string::npos ? 0 : blank + 1;
}

std::vector<std::string> Words(const std::string& text)
{
	std::vector<std::string> words;
	for (size_t pos = text.find_first_not_of(Blanks); pos != std::string::npos; )
	{
		const size_t end = text.find_first_of(Blanks, pos);
		words.push_back(text.substr(pos, end == std::string::npos ? end : end - pos));
		pos = text.find_first_not_of(Blanks, end);
	}
	return words;
}

// Lower case for ASCII and for the Latin-1 letters (À to Þ), byte for byte:
// the folded text keeps the length of the original.
std::string Fold(std::string text)
{
	for (size_t pos = 0; pos < text.size(); ++pos)
	{
		const unsigned char c = text[pos];
		if (c < 0x80)
			text[pos] = tolower(c);
		else if (c == 0xC3 && pos + 1 < text.size())
		{
			const unsigned char next = text[pos+1];
			if (next >= 0x80 && next <= 0x9E && next != 0x97)
				text[pos+1] = next + 0x20;
		}
	}
	return text;
}

}

size_t PredFilter::Replace(const std::string& text)
{
	size_t units = 0;
	for (size_t pos = WordStart(text); pos < text.size(); pos += CharLength(text[pos]))
		units += CharLength(text[pos]) == 4 ? 2 : 1;
	return units;
}

PredFilter::Result PredFilter::Apply(const std::string& text, const std::string& answer)
{
	Result result;

	const json parsed = json::parse(answer, nullptr, false);
	if (parsed.is_discarded() || !parsed.is_object() || !parsed.contains("suites") || !parsed["suites"].is_array())
		return result;
	result.valid = true;

	const size_t start = WordStart(text);
	const std::string typing = text.substr(start);
	const std::string foldedTyping = Fold(typing);
	const size_t endMark = typing.find_last_not_of(EndMarks) + 1;
	const bool typingIsOver = endMark < typing.size();
	const std::string foldedStem = foldedTyping.substr(0, endMark);
	std::vector<std::string> finished = Words(Fold(text.substr(0, start)));

	std::set<std::string> seen;
	for (const json& entry : parsed["suites"])
	{
		if (!entry.is_string())
			continue;
		const std::string raw = entry;
		std::vector<std::string> words = Words(raw.substr(0, raw.find_first_of("\r\n")));

		// The model often starts again from the words already typed.
		for (size_t count = std::min(finished.size(), words.size()); count > 0; --count)
		{
			bool repeated = true;
			for (size_t i = 0; i < count && repeated; ++i)
				repeated = Fold(words[i]) == finished[finished.size() - count + i];
			if (repeated)
			{
				words.erase(words.begin(), words.begin() + count);
				break;
			}
		}

		size_t maxWords = MaxWords;
		if (!typing.empty())
		{
			if (!words.empty() && Fold(words[0]).rfind(foldedTyping, 0) == 0)
				words[0].replace(0, typing.size(), typing);
			else if (typingIsOver)
			{
				// "Bonjour," is a finished word: the model goes on with the
				// next one, and the suggestion still has to start with it.
				if (!words.empty() && !foldedStem.empty() && Fold(words[0]) == foldedStem)
					words.erase(words.begin());
				if (words.empty())
					continue;
				words.insert(words.begin(), typing);
				++maxWords;
			}
			else
				continue;
		}

		if (words.size() > maxWords)
			words.resize(maxWords);

		std::string suggestion;
		for (const std::string& word : words)
			suggestion += (suggestion.empty() ? "" : " ") + word;
		if (suggestion.empty() || !seen.insert(Fold(suggestion)).second)
			continue;

		result.suggestions.push_back(suggestion);
		if (result.suggestions.size() == MaxSuggestions)
			break;
	}
	return result;
}

#ifndef SPEECH_PREDFILTER_H
#define SPEECH_PREDFILTER_H

#include <string>
#include <vector>

/**
 * Turns the model's answer into suggestions (TEXT-PREDICTION SPEC §5.3,
 * §5.4). A pure class.
 *
 * The model gives continuations; this class bounds them and makes them start
 * where the text typed stops. The word being typed is the last run of
 * characters without a blank.
 */
class PredFilter
{
public:
	static constexpr size_t MaxSuggestions = 4;
	static constexpr size_t MaxWords = 5;

	struct Result
	{
		bool				valid = false;	// false: the answer was not readable
		std::vector<std::string>	suggestions;
	};

	// UTF-16 code units of the word being typed at the end of `text`.
	static size_t Replace(const std::string& text);

	// `answer` is the content of the model's message.
	static Result Apply(const std::string& text, const std::string& answer);
};

#endif

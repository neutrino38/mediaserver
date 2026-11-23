#ifndef SPEECH_PREDSESSION_H
#define SPEECH_PREDSESSION_H

#include <memory>
#include <mutex>
#include <string>
#include <nlohmann/json.hpp>
#include "speech/speechbackend.h"
#include "speech/speechsession.h"

/**
 * pred (TEXT-PREDICTION SPEC §5): `predict` in, `predicted` out. The server
 * suggests what follows the text being typed and keeps nothing between two
 * requests: the client sends the text and the last turns each time.
 *
 * One request runs at a time; one more may wait; a newer one replaces it, and
 * the replaced one is answered `superseded`.
 */
class PredSession : public SpeechSession
{
public:
	static constexpr size_t MaxChars = 500;
	static constexpr size_t MaxTurns = 4;

	PredSession(const Params& params, const SpeechBackend& backend);

	// The versioned prompt (src/speech/pred_prompt.txt).
	static const char* Prompt();

	// The user message given to the model. `dialog` holds valid turns.
	static std::string ModelInput(const std::string& lang, const nlohmann::json& dialog, const std::string& text);

protected:
	virtual void FillReady(nlohmann::json& ready) override;
	virtual void OnText(const nlohmann::json& message) override;
	virtual void OnClosed() override;

private:
	struct Request
	{
		nlohmann::json	id;
		nlohmann::json	dialog;
		std::string	text;
	};

	// Caller holds `mutex`.
	void Start(const Request& request);
	// TaskPool thread.
	void Run(const Request& request);
	void SendFailure(const nlohmann::json& id, const std::string& reason);

	const SpeechBackend&	backend;

	std::mutex		mutex;
	bool			running = false;
	std::unique_ptr<Request> waiting;
};

#endif

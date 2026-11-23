#include "speech/predsession.h"

#include <ctime>
#include "log.h"
#include "speech/mistralchat.h"
#include "speech/predfilter.h"

using json = nlohmann::json;

namespace
{

const char* const PredictionPrompt =
#include "pred_prompt.inc"
;

size_t CountChars(const std::string& utf8)
{
	size_t count = 0;
	for (unsigned char c : utf8)
		if ((c & 0xC0) != 0x80)
			++count;
	return count;
}

bool IsTurn(const json& turn)
{
	return turn.is_object() && turn.contains("from") && (turn["from"] == "me" || turn["from"] == "other")
		&& turn.contains("text") && turn["text"].is_string();
}

}

PredSession::PredSession(const Params& params, const SpeechBackend& backend) :
	SpeechSession(params),
	backend(backend)
{
}

const char* PredSession::Prompt()
{
	return PredictionPrompt;
}

std::string PredSession::ModelInput(const std::string& lang, const json& dialog, const std::string& text)
{
	json turns = json::array();
	for (const json& turn : dialog)
		turns.push_back(json{{"qui", turn["from"] == "me" ? "moi" : "autre"}, {"texte", turn["text"]}});
	return json{{"langue", lang}, {"dialogue", turns}, {"message", text}}.dump();
}

void PredSession::FillReady(json& ready)
{
	ready["lang"] = params.lang;
}

void PredSession::SendFailure(const json& id, const std::string& reason)
{
	Send(json{{"type", "error"}, {"id", id}, {"reason", reason}, {"fatal", false}});
}

void PredSession::OnText(const json& message)
{
	if (message["type"] != "predict")
		return SendError("unexpected message", false);

	if (!message.contains("id") || !(message["id"].is_number_integer() || message["id"].is_string()))
		return SendError("predict needs an id, number or string", false);
	const json id = message["id"];

	if (!message.contains("text") || !message["text"].is_string())
		return SendFailure(id, "text must be a string");

	Request request{id, message.value("dialog", json::array()), message["text"]};
	if (!request.dialog.is_array())
		return SendFailure(id, "invalid dialog");
	bool tooLong = CountChars(request.text) > MaxChars || request.dialog.size() > MaxTurns;
	for (const json& turn : request.dialog)
	{
		if (!IsTurn(turn))
			return SendFailure(id, "invalid dialog");
		tooLong = tooLong || CountChars(turn["text"].get_ref<const std::string&>()) > MaxChars;
	}
	if (tooLong)
		return SendFailure(id, "too long");

	std::lock_guard<std::mutex> lock(mutex);
	if (!running)
		return Start(request);
	if (waiting)
		SendFailure(waiting->id, "superseded");
	waiting = std::make_unique<Request>(request);
}

void PredSession::Start(const Request& request)
{
	running = true;
	std::weak_ptr<SpeechSession> self = shared_from_this();
	backend.tasks->Post([self, request]() {
		if (std::shared_ptr<SpeechSession> session = self.lock())
			std::static_pointer_cast<PredSession>(session)->Run(request);
	});
}

void PredSession::Run(const Request& request)
{
	const MistralChat::Request chat = {
		params.config->mistralUrl, backend.apiKey, params.config->predModel, PredictionPrompt,
		ModelInput(params.lang, request.dialog, request.text)};
	const MistralChat::Result result = MistralChat::Complete(chat);
	backend.usage->AddPredTokens(params.account, result.tokens);

	if (!result.error.empty())
	{
		Error("-PredSession: Mistral chat failed: %s [token:%s]\n", result.error.c_str(), params.tokenPrefix.c_str());
		backend.health->Failure(SpeechFunction::Pred, time(NULL), result.error);
		SendFailure(request.id, "backend unavailable");
	}
	else
	{
		const PredFilter::Result filtered = PredFilter::Apply(request.text, result.content);
		if (!filtered.valid)
		{
			backend.health->Discarded(SpeechFunction::Pred);
			SendFailure(request.id, "unreadable answer");
		}
		else
		{
			backend.health->Success(SpeechFunction::Pred, time(NULL));
			Send(json{{"type", "predicted"}, {"id", request.id}, {"replace", PredFilter::Replace(request.text)},
				{"suggestions", filtered.suggestions}});
		}
	}

	std::lock_guard<std::mutex> lock(mutex);
	running = false;
	if (waiting)
	{
		const Request next = *waiting;
		waiting.reset();
		Start(next);
	}
}

void PredSession::OnClosed()
{
	std::lock_guard<std::mutex> lock(mutex);
	waiting.reset();
}

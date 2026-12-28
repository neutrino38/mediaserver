#include <stdlib.h>
#include <strings.h>
#include <nlohmann/json.hpp>
#include "log.h"
#include "loglevelhandler.h"

using json = nlohmann::json;

namespace
{

//Plus grand corps accepté : la requête tient en quelques dizaines d'octets.
const long MaxBodySize = 4096;

int SendJSON(TSession* ses,short code,const json& body)
{
	const std::string text = body.dump(-1,' ',false,json::error_handler_t::replace) + "\n";

	ResponseContentType(ses,(char*)"application/json; charset=utf-8");
	return XmlRpcServer::SendResponse(ses,code,text.c_str(),text.length());
}

int SendProblem(TSession* ses,short code,const std::string& reason)
{
	return SendJSON(ses,code,json{{"error",reason}});
}

} // namespace

bool LogLevelHandler::Apply(const std::string& body,std::string& error)
{
	const json request = json::parse(body,nullptr,false);

	if (request.is_discarded() || !request.is_object())
	{
		error = "invalid JSON object";
		return false;
	}
	//Un champ inconnu est refusé : ignoré, une faute de frappe passerait inaperçue.
	for (auto it = request.begin(); it != request.end(); ++it)
		if (it.key() != "debug")
		{
			error = "unknown field " + it.key();
			return false;
		}
	if (!request.contains("debug") || !request["debug"].is_boolean())
	{
		error = "debug must be true or false";
		return false;
	}

	const bool debug = request["debug"].get<bool>();

	if (debug != Logger::IsDebugEnabled())
	{
		Logger::EnableDebug(debug);
		//Log et non Debug : la bascule doit se lire dans les deux sens.
		Log("-LogLevelHandler: debug logs %s\n",debug ? "enabled" : "disabled");
	}

	return true;
}

int LogLevelHandler::ProcessRequest(TRequestInfo *req,TSession * const ses)
{
	//Le corps est toujours lu en entier, même refusé ou inutile : laissé dans la
	//connexion, il serait pris pour la requête suivante.
	const char* contentLength = RequestHeaderValue(ses,(char*)"content-length");
	const long size = contentLength ? strtol(contentLength,NULL,10) : 0;
	std::string body;

	if (size < 0)
		return SendProblem(ses,400,"invalid Content-Length");
	for (long left = size; left > 0; )
	{
		char chunk[MaxBodySize];
		const long len = left < MaxBodySize ? left : MaxBodySize;

		if (!XmlRpcServer::GetBody(ses,chunk,len))
			return SendProblem(ses,400,"truncated body");
		if (size <= MaxBodySize)
			body.append(chunk,len);
		left -= len;
	}
	if (size > MaxBodySize)
		return SendProblem(ses,413,"body too large");

	if (req->method == m_post)
	{
		//Le type est exigé : un formulaire HTML ne peut pas le poser, donc une
		//page web ouverte par un exploitant ne peut pas basculer le journal.
		const char* type = RequestHeaderValue(ses,(char*)"content-type");
		std::string error;

		if (type == NULL || strncasecmp(type,"application/json",16) != 0)
			return SendProblem(ses,415,"application/json expected");
		if (!Apply(body,error))
			return SendProblem(ses,400,error);
	}
	else if (req->method != m_get)
		return SendProblem(ses,405,"GET or POST expected");

	return SendJSON(ses,200,json{{"debug",Logger::IsDebugEnabled()}});
}

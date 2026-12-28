#ifndef _LOGLEVELHANDLER_H_
#define _LOGLEVELHANDLER_H_
#include <string>
#include "xmlrpcserver.h"

/**
 * /status/loglevel — lit (GET) ou change à chaud (POST) le journal de débogage.
 *
 * Les deux rendent l'état courant, {"debug":true|false}, et le POST prend le
 * même objet. Rien n'est enregistré : au redémarrage, [log] debug de
 * mediaserver.toml reprend la main.
 */
class LogLevelHandler :
	public Handler
{
public:
	virtual int ProcessRequest(TRequestInfo *req,TSession * const ses);

	// Applique le corps d'un POST. false et `error` rempli si le corps est
	// refusé, et rien n'a alors changé.
	static bool Apply(const std::string& body,std::string& error);
};

#endif

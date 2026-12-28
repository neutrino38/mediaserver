#ifndef _XMLRPCSERVER_H_
#define _XMLRPCSERVER_H_
#include <atomic>
#include <xmlrpc.h>
#include <xmlrpc-c/abyss.h>
#include <xmlrpc-c/server_abyss.h>
#include <string>
#include <map>
#include "config.h"
#include "ipaddress.h"


class Handler
{
public:
	virtual int ProcessRequest(TRequestInfo *req,TSession * const ses)=0;
};

class XmlRpcServer
{
public:
	//Abyss's own default.
	static constexpr int DefaultMaxConnections = 15;

	XmlRpcServer(int port);
	//Listens on the given address: no address profile, no /stop, no log file.
	//Abyss stores the peer address in a 16-byte `struct sockaddr`, so
	//SessionGetChannelInfo is only exact on AF_INET.
	XmlRpcServer(const IPEndpoint& listenOn);
	~XmlRpcServer();
	int AddHandler(std::string base,Handler* hnd);
	//Connections served at once, event long-polls included; the next ones
	//wait for a free slot. Call before Start().
	void SetMaxConnections(int max) { maxConnections = max; }
	//`wanted`, lowered to what `descriptors` (RLIMIT_NOFILE) can carry.
	static int FitConnections(int wanted, unsigned long descriptors);

	//Serves until Stop(). 0 when it could not listen.
	int Start();
	int Run();
	int Stop();

	static void RequestHandler(void *par,TSession *ses, abyss_bool *ret);
	static int GetBody(TSession *r,char *body,DWORD bodyLen);
	static int SendResponse(TSession *r, short code, const char *msg, int length);
	static int SendError(TSession * r, short code);
	static int SendError(TSession * r, short code, const char *msg);

protected:
	int DispatchRequest(TSession *ses);

private:
	typedef std::map<std::string,Handler *> LstHandlers;
	std::atomic<bool> running{false};
	int port;
	int maxConnections = DefaultMaxConnections;
	IPEndpoint listenOn;
	TServer srv;
	LstHandlers lstHandlers;

};

#endif

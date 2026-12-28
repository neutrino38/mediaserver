/**
 * test_xmlrpcserver.cpp — la limite de connexions simultanées du port de contrôle.
 */
#include <gtest/gtest.h>

#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "speech_test_util.h"
#include "xmlrpcserver.h"
#include "xmlstreaminghandler.h"

namespace
{

// Tient la connexion comme un long-poll, jusqu'à Release().
class HoldHandler : public Handler
{
public:
	int ProcessRequest(TRequestInfo*, TSession* const ses) override
	{
		++held;
		released.wait();
		return XmlRpcServer::SendResponse(ses, 200, "held", 4);
	}
	void Release() { release.set_value(); }
	std::atomic<int> held{0};

private:
	std::promise<void> release;
	std::shared_future<void> released = release.get_future().share();
};

class PingHandler : public Handler
{
public:
	int ProcessRequest(TRequestInfo*, TSession* const ses) override
	{
		return XmlRpcServer::SendResponse(ses, 200, "pong", 4);
	}
};

int Ping(int port)
{
	return speechtest::Http("127.0.0.1", port, "GET", "/ping").status;
}

// Occupe `holders` connexions, puis dit si une commande est encore servie.
void Check(int max, int holders, bool served)
{
	const int port = speechtest::FreePort();
	HoldHandler hold;
	PingHandler ping;
	XmlRpcServer server(IPAddress::Parse("127.0.0.1").To(port));
	server.SetMaxConnections(max);
	server.AddHandler("/hold", &hold);
	server.AddHandler("/ping", &ping);
	std::thread thread([&] { server.Start(); });
	EXPECT_EQ(200, Ping(port));

	std::vector<std::future<int>> polls;
	for (int i = 0; i < holders; ++i)
		polls.push_back(std::async(std::launch::async, [port] {
			return speechtest::Http("127.0.0.1", port, "GET", "/hold").status;
		}));
	for (int i = 0; i < 500 && hold.held < holders; ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	EXPECT_EQ(holders, hold.held);

	auto command = std::async(std::launch::async, [port] { return Ping(port); });
	const auto wait = served ? std::chrono::seconds(5) : std::chrono::seconds(1);
	EXPECT_EQ(served, command.wait_for(wait) == std::future_status::ready);

	// Une connexion rendue suffit à servir la commande en attente.
	hold.Release();
	EXPECT_EQ(200, command.get());
	for (auto& poll : polls)
		EXPECT_EQ(200, poll.get());
	server.Stop();
	thread.join();
}

}

TEST(XmlRpcServerConnections, UneCommandePasseTantQueLaLimiteNEstPasAtteinte)
{
	Check(40, 39, true);
}

TEST(XmlRpcServerConnections, UneCommandeAttendQuandLaLimiteEstAtteinte)
{
	Check(4, 4, false);
}

TEST(XmlRpcServerConnections, LaValeurEstRameneeALaLimiteDuSysteme)
{
	EXPECT_EQ(15, XmlRpcServer::FitConnections(15, 1024));
	EXPECT_EQ(170, XmlRpcServer::FitConnections(170, 1024));
	EXPECT_EQ(170, XmlRpcServer::FitConnections(171, 1024));
	EXPECT_EQ(4096, XmlRpcServer::FitConnections(4096, 524288));
	EXPECT_EQ(1, XmlRpcServer::FitConnections(15, 4));
}

// Un SIGTERM détruit les files sous des long-polls en cours : le serveur doit
// s'arrêter, pas attendre un thread bloqué sur une file libérée.
TEST(XmlRpcServerConnections, LArretTermineLesLongPollsEnCours)
{
	const int port = speechtest::FreePort();
	XmlStreamingHandler events;
	PingHandler ping;
	XmlRpcServer server(IPAddress::Parse("127.0.0.1").To(port));
	server.SetMaxConnections(40);
	server.AddHandler("/events", &events);
	server.AddHandler("/ping", &ping);
	std::thread thread([&] { server.Start(); });
	ASSERT_EQ(200, Ping(port));

	std::vector<std::future<int>> polls;
	for (int i = 0; i < 20; ++i)
	{
		const std::string path = "/events/" + std::to_string(events.CreateEventQueue());
		polls.push_back(std::async(std::launch::async, [port, path] {
			return speechtest::Http("127.0.0.1", port, "GET", path).status;
		}));
	}
	// Une file lue n'est jamais « idle » : plus aucune, tous les polls sont là.
	for (int i = 0; i < 500 && !events.GetIdleQueues(std::chrono::milliseconds(-1)).empty(); ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	ASSERT_TRUE(events.GetIdleQueues(std::chrono::milliseconds(-1)).empty());

	events.DestroyAllQueues();
	for (auto& poll : polls)
		EXPECT_EQ(200, poll.get());
	server.Stop();
	thread.join();
}

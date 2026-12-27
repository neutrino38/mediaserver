/**
 * test_loglevel.cpp — /status/loglevel : lire et basculer le journal de débogage.
 *
 * Les requêtes passent par un vrai serveur HTTP : méthode, type et corps font
 * partie du contrat.
 */
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <thread>

#include "log.h"
#include "loglevelhandler.h"
#include "speech_test_util.h"
#include <nlohmann/json.hpp>

class LogLevel : public ::testing::Test
{
protected:
	void SetUp() override
	{
		initial = Logger::IsDebugEnabled();
		Logger::EnableDebug(false);
		port = speechtest::FreePort();
		server = std::make_unique<XmlRpcServer>(IPAddress::Parse("127.0.0.1").To(port));
		server->AddHandler("/status/loglevel",&handler);
		thread = std::thread([this] { server->Start(); });
		// Un Stop() avant ServerRun serait perdu : attendre une réponse.
		ASSERT_EQ(200,Request("GET").status);
	}

	void TearDown() override
	{
		server->Stop();
		thread.join();
		Logger::EnableDebug(initial);
	}

	speechtest::HttpResponse Request(const std::string& method,const std::string& body = "",
					 const std::string& type = "application/json")
	{
		return speechtest::Http("127.0.0.1",port,method,"/status/loglevel",type,body);
	}

	bool				initial = false;
	int				port = 0;
	LogLevelHandler			handler;
	std::unique_ptr<XmlRpcServer>	server;
	std::thread			thread;
};

TEST_F(LogLevel, UnPostActivePuisDesactive)
{
	for (bool debug : {true, false})
	{
		const nlohmann::json state = {{"debug",debug}};

		const speechtest::HttpResponse posted = Request("POST",state.dump());
		ASSERT_EQ(200,posted.status);
		EXPECT_EQ(state,nlohmann::json::parse(posted.body));
		EXPECT_EQ(debug,Logger::IsDebugEnabled());

		// Un GET relit l'état et n'y touche pas.
		EXPECT_EQ(state,nlohmann::json::parse(Request("GET").body));
		EXPECT_EQ(debug,Logger::IsDebugEnabled());
	}
}

TEST_F(LogLevel, UneRequeteRefuseeNeChangeRien)
{
	const std::string enable = "{\"debug\":true}";

	for (const char* body : {"", "pas du json", "[]", "{}", "{\"debug\":1}", "{\"debug\":\"true\"}",
				 "{\"debug\":true,\"level\":3}"})
	{
		const speechtest::HttpResponse response = Request("POST",body);
		EXPECT_EQ(400,response.status) << body;
		EXPECT_TRUE(nlohmann::json::parse(response.body).contains("error")) << body;
	}

	EXPECT_EQ(415,Request("POST",enable,"text/plain").status);
	EXPECT_EQ(415,Request("POST",enable,"").status);
	EXPECT_EQ(413,Request("POST",enable + std::string(5000,' ')).status);
	EXPECT_EQ(405,Request("PUT",enable).status);
	EXPECT_FALSE(Logger::IsDebugEnabled());
}

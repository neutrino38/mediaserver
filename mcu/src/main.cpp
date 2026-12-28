#include "filedescriptors.h"
#include "log.h"
#include "xmlrpcserver.h"
#include "xmlhandler.h"
#include "xmlstreaminghandler.h"
#include "websockets.h"
#include "statushandler.h"
#include "loglevelhandler.h"
#include "mcustatushandler.h"
#include "audiomixer.h"
#include "rtmpserver.h"
#include "mcu.h"
#include "broadcaster.h"
#include "jsr309/JSR309Manager.h"
#include "speech/speechservice.h"
#include "websocketserver.h"
#include "websockets.h"
#include "websockettransport.h"
#include "jsr309/WSEndpoint.h"
#include "addressprofiles.h"
#include "interfaceaddresses.h"
#include "stunclient.h"
#include "publicconnectivity.h"
#include <signal.h>
#include <limits.h>
#include <string.h>
#include <unistd.h>
#include <sys/time.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include "amf.h"
#include "dtls.h"
#include "video.h"
#include "hwprobe.h"
#include "mediaserverconfig.h"
#include <sysexits.h>
#include <openssl/crypto.h>

#ifdef MOTELI
#include "moteli/rabbitmqmcu.h"
#include "moteli/rabbitmqserver.h"
#endif

extern "C" {
#include "libavcodec/avcodec.h"
#include "libavfilter/version.h"
}
extern XmlHandlerCmd mcuCmdList[];
extern XmlHandlerCmd broadcasterCmdList[];
extern XmlHandlerCmd jsr309CmdList[];

void log_ffmpeg(void* ptr, int level, const char* fmt, va_list vl)
{
	static int print_prefix = 1;
	char line[1024];


#ifndef MCUDEBUG
	if (level > AV_LOG_ERROR)
		return;
#endif

	//Format the
	av_log_format_line(ptr, level, fmt, vl, line, sizeof(line), &print_prefix);

	//Remove buffer errors
	if (strstr(line,"vbv buffer overflow")!=NULL)
		//exit
		return;
	//Log
	Log(line);
}

// ffmpeg >= 4 est nativement thread-safe : le gestionnaire de verrous
// (av_lockmgr_register / lock_ffmpeg) a ete supprime en ffmpeg 5.

// libmedikit route ses Log()/Debug()/Error() internes via des pointeurs de
// fonctions (SetLogFunctions, cf. libmedikit/log.c) ; sans branchement, ses
// Log() et Error() sont perdus (logfile/errfile restent NULL). On ne peut pas
// inclure <medkit/log.h> ici : ses declarations extern "C" Log/Debug/Error
// sont en conflit avec les inline de include/log.h. On redeclare donc juste
// SetLogFunctions et on branche des wrappers au format du mcu ; la sortie
// suit stdout.
extern "C" void SetLogFunctions(int (*dbg)(const char*, va_list),
				int (*log)(const char*, va_list),
				int (*err)(const char*, va_list));

static int MedkitLogCb(const char *msg, va_list ap)
{
	char buf[80];
	printf("[0x%lx][%s][LOG]", (long)pthread_self(), LogFormatDateTime(buf, sizeof(buf)));
	vprintf(msg, ap);
	fflush(stdout);
	return 1;
}

static int MedkitDebugCb(const char *msg, va_list ap)
{
	if (Logger::IsDebugEnabled())
	{
		char buf[80];
		printf("[0x%lx][%s][DBG]", (long)pthread_self(), LogFormatDateTime(buf, sizeof(buf)));
		vprintf(msg, ap);
	}
	return 1;
}

static int MedkitErrorCb(const char *msg, va_list ap)
{
	char buf[80];
	printf("[0x%lx][%s][ERR]", (long)pthread_self(), LogFormatDateTime(buf, sizeof(buf)));
	vprintf(msg, ap);
	return 0;
}

static XmlRpcServer * gserver = NULL;
static XmlStreamingHandler * geventHandlers[2] = { NULL, NULL };


void signing_handler(int sig)
{
    for (int i=0; i<2; i++)
    {
        if ( geventHandlers[i] != NULL) geventHandlers[i]->DestroyAllQueues();
    }
    Log("Stopping mediaserver ....\n");
    if (gserver) gserver->Stop();
}


// OpenSSL >= 1.1.0 gere son verrouillage en interne : les callbacks
// CRYPTO_set_locking_callback / CRYPTO_set_id_callback ont ete supprimes
// (macros no-op sous OpenSSL 3.x). L'ancien gestionnaire de verrous
// (init_locks / kill_locks) n'est donc plus necessaire.

int main(int argc,char **argv)
{
	//Instant de demarrage : la SEULE source de l'uptime publie par
	///status/general. Pris avant tout le reste, pour que l'uptime soit celui du
	//processus et non celui d'un objet cree plus tard.
	const time_t startedAt = time(NULL);

	//Brancher les logs de libmedikit sur ceux du mcu (stdout)
	SetLogFunctions(MedkitDebugCb, MedkitLogCb, MedkitErrorCb);

	//Init random
	srand(time(NULL));

	//Init open ssl lib
        OPENSSL_init_ssl(OPENSSL_INIT_LOAD_SSL_STRINGS | OPENSSL_INIT_LOAD_CRYPTO_STRINGS, NULL);

	//La ligne de commande ne porte aucun réglage : ils sont tous dans le
	//fichier (docs/conception/CONFIG-TOML/SPEC.md §2).
	std::string configPath = MediaserverConfig::DefaultPath;
	bool check = false;
	bool hwprobe = false;

	for(int i=1;i<argc;i++)
	{
		if (strcmp(argv[i],"-h")==0 || strcmp(argv[i],"--help")==0)
		{
			printf("Mediaserver version %s %s\r\n",MCUVERSION,MCUDATE);
			printf("Usage: mediaserver [--config <file>] [--check] [--hwprobe] [-h]\r\n\r\n"
				" --config <file>  Configuration file (default: %s).\r\n"
				"                  Every setting lives there, as a TOML key; the file shipped\r\n"
				"                  with the package lists them all, commented, with their default\r\n"
				" --check          Validate the configuration file, then exit\r\n"
				" --hwprobe        Test each GPU capability on real pictures, print one\r\n"
				"                  \"hwprobe <capability> <ok|absent|echec> <detail>\" line per\r\n"
				"                  verdict, then exit without starting any server.\r\n"
				"                  The configuration file is not read\r\n"
				" -h, --help       Print this help\r\n",
				MediaserverConfig::DefaultPath);
			return 0;
		}
		else if (strcmp(argv[i],"--config")==0 && (i+1<argc))
			configPath = argv[++i];
		else if (strcmp(argv[i],"--check")==0)
			check = true;
		else if (strcmp(argv[i],"--hwprobe")==0)
			hwprobe = true;
		else
		{
			Error("-MCU cannot start: unexpected argument '%s'; settings live in the configuration file, see --help\n",argv[i]);
			return EX_USAGE;
		}
	}

	//La sonde fille est relancée sans --config (hwprobe.cpp) : elle n'a besoin
	//d'aucun réglage, et un fichier illisible ne doit pas fausser son verdict.
	std::shared_ptr<const MediaserverConfig> config = std::make_shared<MediaserverConfig>();
	if (!hwprobe)
	{
		std::string error;
		config = MediaserverConfig::Load(configPath,error);
		if (!config)
		{
			Error("-MCU cannot start: %s\n",error.c_str());
			return EX_CONFIG;
		}
		if (check)
		{
			printf("%s: configuration OK\n",configPath.c_str());
			return 0;
		}
	}

	Logger::EnableDebug(config->logDebug);

	//Dump core on fault
	rlimit l = {RLIM_INFINITY,RLIM_INFINITY};
	//Set new limit
        setrlimit(RLIMIT_CORE, &l);

	//Avant l'API de contrôle, qui compte ses connexions sur cette limite. La
	//réserve garde de quoi la servir quand les appels ont pris tout le reste.
	Log("-Open files: %lu at most\n",FileDescriptors::RaiseLimit());
	FileDescriptors::SetReserve(3ul*config->controlMaxConnections+64);

	//Set log level
	av_log_set_callback(log_ffmpeg);

	//Ignore SIGPIPE
	signal( SIGPIPE, SIG_IGN );
	signal( SIGINT, signing_handler );
	signal( SIGTERM, signing_handler );
	//Hack to allocate fd =0 and avoid bug closure
	int fdzero = socket(AF_INET, SOCK_STREAM, 0);

	//Accélération matérielle : éteinte si [media] hwaccel = false le demande.
	//L'extinction a lieu AVANT la sonde qui suit, donc avant que le moindre
	//codec ait pu prendre une référence sur le device — un device déjà distribué
	//survivrait chez son porteur.
	if (!config->hwaccel)
	{
		Pict::DisableVAAPI();
		Log("-Acceleration materielle DESACTIVEE par [media] hwaccel = false : tout le traitement video se fera sur CPU\n");
	}
#if LIBAVFILTER_VERSION_MAJOR < 11
	//La composition GPU exige l'API segment de libavfilter 11 (ffmpeg 8).
	else
	{
		Pict::DisableVAAPI();
		Log("-Acceleration materielle DESACTIVEE : libavfilter %d < 11 (ffmpeg 8 requis), tout le traitement video se fera sur CPU\n", LIBAVFILTER_VERSION_MAJOR);
	}
#else
	else
	{
		//Sonde hors processus (ADR 002), AVANT que ce processus n'ouvre le
		//device : un driver qui tue la sonde ne tue pas le serveur.
		if (!hwprobe)
		{
			std::vector<HwProbeVerdict> verdicts = RunHwProbeChild(config->hwprobeTimeoutSecs);
			for (const HwProbeVerdict& v : verdicts)
				if (v.state == HwProbeState::Failed)
					Error("-hwprobe %s %s %s\n", v.capability.c_str(), HwProbeStateName(v.state), v.detail.c_str());
				else
					Log("-hwprobe %s %s %s\n", v.capability.c_str(), HwProbeStateName(v.state), v.detail.c_str());
			ApplyHwProbe(verdicts);
		}
		//Sonde (et crée si possible) le device VAAPI partagé une bonne fois au
		//démarrage — le même device que les décodeurs, les encodeurs et le graphe de
		//composition des mosaïques utiliseront. Le verdict est ainsi visible en tête
		//de log plutôt que découvert au premier appel.
		if (Pict::GetVAAPIDevice())
			Log("-Acceleration materielle VAAPI DISPONIBLE : decodage/encodage/composition video sur GPU actives (repli CPU automatique au cas par cas)\n");
		else
			Log("-Acceleration materielle VAAPI INDISPONIBLE : tout le traitement video se fera sur CPU\n");
	}
#endif

	//Mode sonde : juge le GPU et sort, sans démarrer aucun serveur.
	if (hwprobe)
	{
		RunHwProbe(stdout);
		return 0;
	}

	//Create servers
	XmlRpcServer	server(config->controlPort);
	server.SetMaxConnections(config->controlMaxConnections);
	RTMPServer	rtmpServer;
	WebSocketServer wsServer;

	//Log version
	Log("-MCU Version %s %s\r\n",MCUVERSION,MCUDATE);
        gserver = &server;

	//Table des profils d'adressage (NETWORK-CONFIGURATION.md) : ce que le serveur peut lier,
	//et ce qu'il annonce. Construite ici, avant toute initialisation de serveur —
	//sans adresse annonçable aucun SDP joignable ne peut être publié, donc chaque
	//appel échouerait à la réponse. Un refus de démarrer est la panne honnête,
	//visible tout de suite et au bon endroit, plutôt qu'un serveur en apparence
	//sain qui casse appel par appel.
	{
		std::string error;

		//Le contrôleur a-t-il dit quelque chose de l'adressage ?
		const bool explicitAddressing = !config->publicIp.empty() || !config->internalIp.empty() ||
		                                !config->publicIf.empty() || !config->internalIf.empty();

		//public_ip : littéral v4/v6 ou nom d'hôte. SetAnnouncedIp valide,
		//résout et journalise ; la table reprend son résultat canonique.
		for (const std::string& publicIp : config->publicIp)
		{
			if (!RTPSession::SetAnnouncedIp(publicIp.c_str()))
			{
				Error("-MCU cannot start: network.public_ip \"%s\" is not a usable address.\n",publicIp.c_str());
				return -1;
			}

			if (!AddressProfiles::AddPublic(IPAddress::Parse(RTPSession::GetAnnouncedIp()),error))
			{
				Error("-MCU cannot start: network.public_ip %s: %s\n",publicIp.c_str(),error.c_str());
				return -1;
			}
		}

		for (const std::string& internalIp : config->internalIp)
		{
			if (!AddressProfiles::AddInternal(IPAddress::Parse(internalIp),error))
			{
				Error("-MCU cannot start: network.internal_ip %s: %s\n",internalIp.c_str(),error.c_str());
				return -1;
			}
		}

		//public_if / internal_if : an address written by hand wins, family by family.
		if (!config->publicIf.empty() || !config->internalIf.empty())
		{
			std::vector<InterfaceAddresses::Interface> interfaces;
			if (!InterfaceAddresses::ReadAll(interfaces,error))
			{
				Error("-MCU cannot start: cannot read the network interfaces: %s\n",error.c_str());
				return -1;
			}

			struct Side { const char* key; const std::string& name; const std::string& family; bool internal; };
			const Side sides[] = {
				{ "public_if",   config->publicIf,   config->publicFamily,   false },
				{ "internal_if", config->internalIf, config->internalFamily, true  },
			};

			for (const Side& side : sides)
			{
				if (side.name.empty())
					continue;

				for (const int family : { AF_INET, AF_INET6 })
				{
					if (side.family != "both" && side.family != (family == AF_INET ? "v4" : "v6"))
						continue;

					const AddressProfiles::Id id = side.internal
						? (family == AF_INET ? AddressProfiles::InternalV4 : AddressProfiles::InternalV6)
						: (family == AF_INET ? AddressProfiles::PublicV4 : AddressProfiles::PublicV6);

					if (AddressProfiles::IsAvailable(id))
					{
						Log("-Profile %s: %s written by hand, interface %s not read for it\n",
						    AddressProfiles::NameOf(id),side.internal ? "internal_ip" : "public_ip",side.name.c_str());
						continue;
					}

					IPAddress address;
					if (!InterfaceAddresses::Select(interfaces,side.name,family,side.internal,address,error))
					{
						Error("-MCU cannot start: network.%s: %s\n",side.key,error.c_str());
						return -1;
					}

					const AddressProfiles::Source source = AddressProfiles::Source::Interface;
					const bool added = side.internal ? AddressProfiles::AddInternal(address,error,source,side.name)
					                                 : AddressProfiles::AddPublic(address,error,source,side.name);
					if (!added)
					{
						Error("-MCU cannot start: network.%s %s: %s\n",side.key,side.name.c_str(),error.c_str());
						return -1;
					}

					Log("-Profile %s: %s (interface %s, auto)\n",
					    AddressProfiles::NameOf(id),address.ToString().c_str(),side.name.c_str());
				}
			}
		}

		//AUCUNE adresse demandée : on détecte la nôtre — la première adresse
		//annonçable du nom d'hôte, qui peut parfaitement être une RFC 1918. Elle
		//devient le profil public : « public » désigne ici le côté extérieur du
		//serveur, pas la classe de l'adresse. Aucune détection de NAT
		//dans ce cas : rien ne dit qu'il y en a un, et deviner l'adresse vue de
		//l'extérieur sans que personne ne l'ait demandé serait une initiative
		//que l'exploitant n'a pas prise.
		if (!explicitAddressing)
		{
			const char* detected = RTPSession::GetAnnouncedIp();

			if (!detected || !*detected)
			{
				char hostname[HOST_NAME_MAX];

				//Le nom qu'on a tenté de résoudre fait partie du diagnostic
				if (gethostname(hostname, sizeof hostname)!=0)
					strcpy(hostname,"(unknown)");

				Error("-MCU cannot start: no IP address to announce in the SDP.\n"
				      "  The c= line and the ICE candidates of every call need one, and it cannot be\n"
				      "  guessed from the control channel.\n"
				      "  Host name \"%s\" does not resolve to an announceable address.\n"
				      "  Fix it with one of:\n"
				      "    - set public_ip = [\"<ip>\"] in [network] (mandatory behind a NAT: the address\n"
				      "      the peers reach, which is not the one bound locally),\n"
				      "    - set internal_ip = [\"<ip>\"] in [network] if this server only serves an\n"
				      "      internal network,\n"
				      "    - or make \"%s\" resolve to the host address (/etc/hosts or DNS).\n",
				      hostname,hostname);

				//On ne démarre pas
				return -1;
			}

			Log("-RTPSession announced IP auto-detected as \"%s\"\n",detected);

			if (!AddressProfiles::AddPublic(IPAddress::Parse(detected),error,AddressProfiles::Source::Hostname))
			{
				Error("-MCU cannot start: auto-detected address: %s\n",error.c_str());
				return -1;
			}
		}

		//--nat : l'adresse vue de l'extérieur. « auto » la DÉCOUVRE par STUN, et
		//vérifie au passage que le NAT est bien 1:1 — sans quoi les ports RTP
		//annoncés dans nos SDP seraient faux (voir stunclient.h).
		if (strcasecmp(config->nat.c_str(),"auto")==0)
		{
			const IPAddress local = AddressProfiles::BindAddress(AddressProfiles::PublicV4);

			//Réservé au cas qu'il sert : une adresse privée v4 réellement
			//attachée. Sur une adresse publique il n'y a rien à découvrir ; sans
			//--public-ip il n'y a pas de socket à sonder depuis la bonne
			//interface, et le résultat vaudrait pour n'importe quel chemin.
			if ((config->publicIp.empty() && config->publicIf.empty()) || !local.IsSet() || !local.IsPrivateV4())
			{
				Error("-MCU cannot start: network.nat = \"auto\" requires network.public_ip = [\"<adresse RFC 1918 attachee a l'hote>\"]\n"
				      "  or network.public_if naming the interface that carries it.\n"
				      "  C'est l'adresse locale depuis laquelle le serveur STUN est interroge ;\n"
				      "  sur une adresse publique il n'y a pas de NAT a decouvrir.\n");
				return -1;
			}

			IPEndpoint stunServer;
			if (!StunClient::ParseServer(config->stunServer.c_str(),stunServer,error))
			{
				Error("-MCU cannot start: network.stun_server: %s\n",error.c_str());
				return -1;
			}

			Log("-NAT auto: interrogation du serveur STUN %s depuis %s\n",
			    stunServer.ToString().c_str(),local.ToString().c_str());

			IPAddress discovered;
			bool      oneToOne = false;

			if (!StunClient::Discover(local,stunServer,discovered,oneToOne,error))
			{
				Error("-MCU cannot start: network.nat auto: %s\n",error.c_str());
				return -1;
			}

			//Le NAT translate les ports : l'adresse est bonne, mais les ports
			//RTP que nous annoncerions ne seraient pas ceux que le pair doit
			//joindre. Annoncer quand même produirait des appels muets, sans un
			//mot dans le log — refuser est la seule reponse honnete.
			if (!oneToOne)
			{
				Error("-MCU cannot start: network.nat auto: adresse publique %s decouverte, mais %s\n"
				      "  Un NAT qui translate les ports rend faux TOUS les ports RTP annonces.\n"
				      "  Configurer le routeur en NAT 1:1, ou ecrire nat = \"<adresse>\" en connaissance de cause.\n",
				      discovered.ToString().c_str(),error.c_str());
				return -1;
			}

			Log("-NAT auto: adresse publique %s, NAT 1:1 confirme (ports conserves)\n",
			    discovered.ToString().c_str());

			if (!AddressProfiles::SetNat(discovered,error))
			{
				Error("-MCU cannot start: network.nat auto: %s\n",error.c_str());
				return -1;
			}
		}
		else if (!config->nat.empty() && !AddressProfiles::SetNat(IPAddress::Parse(config->nat),error))
		{
			Error("-MCU cannot start: network.nat: %s\n",error.c_str());
			return -1;
		}

		if (!config->defaultProfile.empty())
		{
			//Nom déjà contrôlé par MediaserverConfig::Parse
			AddressProfiles::Id id = AddressProfiles::PublicV4;
			AddressProfiles::ParseId(config->defaultProfile.c_str(),id);

			if (!AddressProfiles::SetDefault(id,error))
			{
				Error("-MCU cannot start: network.default_profile: %s\n",error.c_str());
				return -1;
			}
		}

		//Contrôles croisés : c'est ici que --nat sans --public-ip v4, ou un
		//profil par défaut indisponible, font échouer le démarrage. L'ordre des
		//options n'a donc aucune importance.
		if (!AddressProfiles::Freeze(error))
		{
			Error("-MCU cannot start: adressage: %s\n",error.c_str());
			return -1;
		}

		//Le profil par défaut décide de l'adresse annoncée par les appels qui
		//n'en demandent aucun : les deux sources restent alignées.
		const IPAddress announced = AddressProfiles::AnnouncedAddress(AddressProfiles::Default());
		if (announced.IsSet())
			RTPSession::SetAnnouncedIp(announced.ToString().c_str());

		Log("-Profils d'adressage :\n%s",AddressProfiles::Describe().c_str());
	}



	//Set DTLS certificate
	DTLSConnection::SetCertificate(config->tlsCert.c_str(),config->tlsKey.c_str());
	//Log
	Log("-Set SSL certificate files [crt:\"%s\",key:\"%s\"]\n",config->tlsCert.c_str(),config->tlsKey.c_str());

	//Init DTLS
	if (DTLSConnection::ClassInit()) {
	//Print hashes
		Log("-DTLS SHA1   local fingerprint \"%s\"\n",DTLSConnection::GetCertificateFingerPrint(DTLSConnection::SHA1).c_str());
		Log("-DTLS SHA256 local fingerprint \"%s\"\n",DTLSConnection::GetCertificateFingerPrint(DTLSConnection::SHA256).c_str());
	}
	// DTLS not available.
	else {
		Error("DTLS initialization failed, no DTLS available\n");
	}
	//
	//Create services
	//0 seulement après un arrêt demandé : sinon systemd ne relance pas
	int exitCode = EXIT_FAILURE;
	MCU		mcu;
	Broadcaster	broadcaster;
	JSR309Manager	jsr309Manager;
	//Le client du speech-server : ses flux passent par le réacteur de wsServer.
	//Déclaré ici, avant le premier goto server_init_failed.
	SpeechService	speech(wsServer,config->speechUrl,config->speechStreamingUrl,config->speechAccount);
	PublicConnectivity connectivity(config->stunServer,config->stunCheckSecs);

#ifdef MOTELI
	McuRabbitServer rqServer(config->moteliHost.empty() ? NULL : config->moteliHost.c_str(), config->moteliQueue.c_str());
	McuRabbitHandler rqHandler(&mcu);
#endif

	//Create xml cmd handlers for the mcu and broadcaster
	XmlHandler xmlrpcmcu(mcuCmdList,(void*)&mcu);
	XmlHandler xmlrpcbroadcaster(broadcasterCmdList,(void*)&broadcaster);
	XmlHandler xmlrpcjsr309(jsr309CmdList,(void*)&jsr309Manager);

	//Create upload handlers
	UploadHandler uploadermcu(&mcu);

	McuStatusHandler mcustatus(&mcu);

	//Create http streaming for service events
	XmlStreamingHandler xmleventjsr309;
	XmlStreamingHandler xmleventmcu;

	geventHandlers[0] = &xmleventjsr309;
	geventHandlers[1] = &xmleventmcu;
	
	//And default status hanlder
	StatusHandler status(&mcu,&jsr309Manager,startedAt,config->eventQueueExpiresSecs,&speech,&connectivity);

	//Bascule a chaud du journal de debogage
	LogLevelHandler loglevel;

	//Init de mcu
	mcu.Init(&xmleventmcu,config->eventQueueExpiresSecs);
	//Init the broadcaster
	broadcaster.Init();
	//INit the jsr309
	jsr309Manager.Init(&xmleventjsr309,config->eventQueueExpiresSecs);
	jsr309Manager.SetSpeechService(speech.IsConfigured() ? &speech : NULL);

	//Add the rtmp application from the mcu to the rtmp server
	rtmpServer.AddApplication(L"mcu/",&mcu);
	rtmpServer.AddApplication(L"mcutag/",&mcu);
	//Add the rtmp applications from the broadcaster to the rmtp server
	rtmpServer.AddApplication(L"broadcaster/publish",&broadcaster);
	rtmpServer.AddApplication(L"broadcaster",&broadcaster);
	//Append mcu cmd handler to the http server
	server.AddHandler("/mcu",&xmlrpcmcu);
	server.AddHandler("/broadcaster",&xmlrpcbroadcaster);
	server.AddHandler("/jsr309",&xmlrpcjsr309);
	server.AddHandler(JSR309_EVENTS_PREFIX,&xmleventjsr309);
	server.AddHandler("/events/mcu",&xmleventmcu);

	//Add uploaders
	server.AddHandler("/upload/mcu/app/",&uploadermcu);
	
	//Add websocket handlers
	wsServer.AddHandler("/jsr309", &jsr309Manager );
	//S5 : la porte texte-sur-WebSocket de l'API conférence
	//(/mcu/<confId>/<token>). Préfixes disjoints de /jsr309, le routage par
	//préfixe du WebSocketServer les départage sans ambiguïté.
	wsServer.AddHandler("/mcu", &mcu );
	//Add the html status handler
	server.AddHandler("/status/general",&status);
	server.AddHandler("/status/loglevel",&loglevel);
        server.AddHandler("/status/mcu",&mcustatus);
	//Init the rtmp server
	if (! rtmpServer.Init(config->rtmpPort)) goto server_init_failed;

	//Set port ramge
	if (!RTPSession::SetPortRange(config->rtpMinPort,config->rtpMaxPort))
		//Using default ones
		Log("-RTPSession using default port range [%d,%d]\n",RTPSession::GetMinPort(),RTPSession::GetMaxPort());

	//Set default video mixer vad period
	VideoMixer::SetVADDefaultChangePeriod(config->vadPeriodMs);

	//WebSocket TLS : seul [websocket] secure active wss:// ; certificat et clé
	//par défaut sont ceux de [tls].
	if (config->websocketSecure)
	{
		wsServer.SetSecure(true, config->websocketCert.c_str(), config->websocketKey.c_str());
		Log("-WebSocket secure (wss://) enabled [crt:\"%s\",key:\"%s\"]\n", config->websocketCert.c_str(), config->websocketKey.c_str());
	} else {
		Log("-WebSocket in clear mode (ws://)\n");
	}

	//WebSocket TLS, côté CLIENT : ce que l'on EXIGE d'un serveur wss:// que
	//l'on appelle (jambes texte sortantes), et non ce que l'on présente. Le
	//contexte est bâti ICI : une autorité illisible doit se voir au démarrage,
	//pas au premier appel réel.
	if (!WebSocketTlsTransport::SetClientConfig(config->websocketClientVerify, config->websocketClientCa))
	{
		Error("-MCU cannot start: unusable WebSocket client TLS configuration [ca:\"%s\"]\n",
		      config->websocketClientCa.c_str());
		goto server_init_failed;
	}
	if (!config->websocketClientVerify)
		Log("-WebSocket client: peer certificate verification DISABLED\n");
	else if (!config->websocketClientCa.empty())
		Log("-WebSocket client: extra CA [\"%s\"]\n", config->websocketClientCa.c_str());

	//Init web socket server
	if ( ! wsServer.Init(config->websocketPort) ) goto server_init_failed;
	
	if (!config->websocketHost.empty())
		WSEndpoint::SetLocalHost(const_cast<char*>(config->websocketHost.c_str()));

	WSEndpoint::SetLocalPort(config->websocketPort);
	//Le schéma que GetMediaCandidates annoncera : ws:// ou wss://, sur le même port.
	WSEndpoint::SetLocalSecure(config->websocketSecure);
	//Le serveur qui ouvrira les jambes texte SORTANTES (mode client, où le
	//mediaserver joue le navigateur). Le même réacteur tient les deux sens.
	WSEndpoint::SetServer(&wsServer);

	//Après wsServer.Init : les flux speech sont des connexions sortantes de son
	//réacteur, et la configuration TLS cliente est posée plus haut.
	speech.Start();
	connectivity.Start();

#ifdef MOTELI
	if(!config->moteliHost.empty()) rqServer.Start(&rqHandler);
#endif
	//Run it
	if (server.Start())
		exitCode = EXIT_SUCCESS;

server_init_failed:
	//Avant le réacteur : ni jeton ni connexion sortante ne doivent viser un
	//serveur arrêté. Les flux encore tenus par des sessions sont fermés ici.
	speech.End();
	connectivity.End();
	wsServer.End();
	//End the rtmp server
	rtmpServer.End();
#ifdef MOTELI
	rqServer.Stop();
#endif
	//End the mcu
	mcu.End();
	//End the broadcaster
	broadcaster.End();
	//End the jsr309
	jsr309Manager.End();

	return exitCode;
}


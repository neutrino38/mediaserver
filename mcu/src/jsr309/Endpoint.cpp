/* 
 * File:   Endpoint.cpp
 * Author: Sergio
 * 
 * Created on 7 de septiembre de 2011, 0:59
 */
#include "log.h"
#include "Endpoint.h"
#include "ipaddress.h"
#include "RTPEndpoint.h"
#include "WSEndpoint.h"
#include "DCEndpoint.h"
#include "amr/amrpayload.h"

#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#include <stdio.h>

//Etiquette du reacteur : la trace de tour long (RtpSessionSet::LongTurnUs) ne
//nomme que le groupe, elle doit donc dire de quelle jambe il s'agit. L'adresse
//suffit a l'identifier, et le nom de l'Endpoint est un wstring que le controleur
//choisit.
static std::string PollGroupName(const void* owner,const char* suffix)
{
	char buffer[64];
	snprintf(buffer,sizeof(buffer),"jsr309-%p-%s",owner,suffix);
	return buffer;
}

Endpoint::Endpoint(std::wstring name,bool audioSupported,bool videoSupported,bool textSupported,bool bundle)
	: eventSource(name)
	, mediaGroup(PollGroupName(this,"media").c_str())
	, videoGroup(PollGroupName(this,"video").c_str())
	, nextVideoRole(MediaFrame::VIDEO_EXTRA)
	, bundle(bundle)
{
	//Store name
	this->name = name;
	//Nullify

	//If audio. En BUNDLE, la jambe audio porte le transport de toutes les
	//autres : elle existe même quand l'appel n'a pas d'audio.
	if (audioSupported || bundle)
		//Create endpoint
		SetPort(MediaFrame::Audio, MediaFrame::VIDEO_MAIN, std::shared_ptr<Port>(new RTPEndpoint(MediaFrame::Audio)));
	//If video
	if (videoSupported)
	{
		//Create endpoint
		SetPort(MediaFrame::Video, MediaFrame::VIDEO_MAIN, std::shared_ptr<Port>(new RTPEndpoint(MediaFrame::Video)));
		SetPort(MediaFrame::Video, MediaFrame::VIDEO_SLIDES, std::shared_ptr<Port>(new RTPEndpoint(MediaFrame::Video, MediaFrame::VIDEO_SLIDES)));
	}
	//If video
	if (textSupported)
	{
		SetPort(MediaFrame::Text, MediaFrame::VIDEO_MAIN, std::shared_ptr<Port>(new RTPEndpoint(MediaFrame::Text)));
	}
	estimator.SetEventSource(&eventSource);
	estimator2.SetEventSource(&eventSource);
}

Endpoint::~Endpoint()
{
}

//§3.6 : deux reacteurs par jambe. Un decodage video coute des dizaines de ms
//dans le thread du reacteur (lot 4b) : l'audio ne doit jamais l'attendre.
void Endpoint::JoinPollGroup(const std::shared_ptr<Port>& port, MediaFrame::Type media)
{
	//Un port qui n'est pas une session RTP n'a pas de socket a poll (WSEndpoint).
	//Le test porte sur la FORME du transport, pas sur ce qu'il porte : un data
	//channel (DCEndpoint) derive de RTPEndpoint et se bat comme une jambe RTP.
	RTPEndpoint* rtp = port ? dynamic_cast<RTPEndpoint*>(port.get()) : NULL;

	if (!rtp)
		return;

	RtpSessionSet& group = GetPollGroup(media);

	//Demarre a la demande : un Endpoint sans jambe video ne paie pas ce thread.
	group.Start();
	//Refuse apres Init : c'est pourquoi l'appel precede celui du port.
	rtp->SetPollGroup(&group);
}

void Endpoint::PreparePort(const std::shared_ptr<Port>& port, MediaFrame::Type media)
{
	RTPEndpoint* rtp = port ? dynamic_cast<RTPEndpoint*>(port.get()) : NULL;
	RTPEndpoint* carrier = bundle ? GetRTPEndpoint(MediaFrame::Audio) : NULL;

	if (rtp && carrier && rtp != carrier)
		rtp->JoinCarrier(carrier);
	else
		JoinPollGroup(port,media);
}

//Methods
int Endpoint::Init()
{
	//Dans l'ordre de la map : l'audio d'abord, la porteuse d'un BUNDLE.
	Ports all = GetPorts();
	for (Ports::iterator it=all.begin(); it!=all.end(); ++it)
	{
		const MediaFrame::Type media = (MediaFrame::Type)it->first.first;
		const MediaFrame::MediaRole role = (MediaFrame::MediaRole)it->first.second;
		std::shared_ptr<Port> port = it->second;

		PreparePort(port,media);
		if (port->Init() < 0)
			return -1;
		if ( media == MediaFrame::Video && port->GetTransport() == MediaFrame::RTP )
		{
			std::shared_ptr<RTPEndpoint> rtp = std::dynamic_pointer_cast<RTPEndpoint>(port);
			rtp->SetRemoteRateEstimator(role == MediaFrame::VIDEO_MAIN ? &estimator : &estimator2);
		}
	}
	return 0;
}

int Endpoint::End()
{
	Log(">End endpoint\n");

	Ports all = GetPorts();
	//En BUNDLE, la porteuse (l'audio, en tête de map) s'arrête après les
	//sessions jointes.
	if (bundle)
		for (Ports::reverse_iterator it=all.rbegin(); it!=all.rend(); ++it)
			it->second->End();
	else
		for (Ports::iterator it=all.begin(); it!=all.end(); ++it)
			it->second->End();

	Log("<End endpoint\n");
	return 0;
}

int Endpoint::CreateVideoStream()
{
	int role;
	RemoteRateEstimator* streamEstimator;
	{
		std::lock_guard<std::mutex> lock(portsMutex);
		role = nextVideoRole++;
		std::unique_ptr<RemoteRateEstimator>& e = extraEstimators[role];
		e.reset(new RemoteRateEstimator());
		e->SetEventSource(&eventSource);
		streamEstimator = e.get();
	}

	std::shared_ptr<Port> port(new RTPEndpoint(MediaFrame::Video,(MediaFrame::MediaRole)role));
	PreparePort(port,MediaFrame::Video);
	if (port->Init() < 0)
	{
		std::lock_guard<std::mutex> lock(portsMutex);
		extraEstimators.erase(role);
		return Error("-Endpoint::CreateVideoStream: cannot open the stream\n");
	}
	std::dynamic_pointer_cast<RTPEndpoint>(port)->SetRemoteRateEstimator(streamEstimator);

	SetPort(MediaFrame::Video,(MediaFrame::MediaRole)role,port);
	Log("-Endpoint::CreateVideoStream [%ls,role:%d]\n",name.c_str(),role);
	return role;
}

int Endpoint::DeleteVideoStream(MediaFrame::MediaRole role)
{
	if (role < MediaFrame::VIDEO_EXTRA)
		return Error("-Endpoint::DeleteVideoStream: role %d is not deletable\n",(int)role);

	std::shared_ptr<Port> port;
	{
		std::lock_guard<std::mutex> lock(portsMutex);
		Ports::iterator it = ports.find(PortKey(MediaFrame::Video,role));
		if (it == ports.end())
			return Error("-Endpoint::DeleteVideoStream: no video stream of role %d\n",(int)role);
		port = it->second;
		ports.erase(it);
	}

	Log("-Endpoint::DeleteVideoStream [%ls,role:%d]\n",name.c_str(),(int)role);
	port->Detach();
	port->End();
	return 1;
}

//La question est « ce port a-t-il un transport de forme RTP ? », et non « ce port
//porte-t-il du RTP ? ». Un data channel (DCEndpoint) EST une jambe ICE + DTLS +
//UDP : elle dérive de RTPEndpoint, et c'est ce qui fait marcher sans y toucher
//SetRemoteCryptoDTLS, les credentials STUN, AddICECandidate, ArmRTPTimeout et
//StartSending sur une jambe texte-sur-data-channel. Un test d'égalité sur le
//transport rendait NULL et toute la configuration de sécurité tombait.
RTPEndpoint* Endpoint::GetRTPEndpoint(MediaFrame::Type media, MediaFrame::MediaRole role)
{
    std::shared_ptr<Port> p = GetPort(media, role);

    return p ? dynamic_cast<RTPEndpoint*>(p.get()) : NULL;
}

int Endpoint::StartSending(MediaFrame::Type media,char *sendIp,int sendPort,RTPMap& rtpMap, MediaFrame::MediaRole role)
{
	//Get enpoint
	RTPEndpoint* rtp = GetRTPEndpoint(media, role);
	std::shared_ptr<Port> p = GetPort(media, role);
	
	//Check 
	if (!p)
		//Init it
		return Error("No media supported");

	//Stop sending for a while
	p->StopSending();

	//Set remote endpoint
	if (rtp != NULL)
	{
	    if(!rtp->SetRemotePort(sendIp,sendPort))
		//Error
		return Error("Error SetRemotePort\n");

	    //Set sending map
	    rtp->SetSendingRTPMap(rtpMap);

	    //Phase 5 : le PT d'émission est maintenant connu — affine les bornes
	    //négociées par codec et pousse-les au producteur attaché, AVANT que
	    //l'encodeur n'ouvre (ou pour qu'il ré-ouvre) avec elles.
	    p->RefineNegotiatedForSending(rtpMap);
	}

	//And send
	return p->StartSending();
}

int Endpoint::AddICECandidate(MediaFrame::Type media,const char* candidate, MediaFrame::MediaRole role)
{
	//Récupère le flux RTP concerné (audio/vidéo/texte)
	RTPEndpoint* rtp = GetRTPEndpoint(media, role);

	//Check
	if (!rtp)
		return Error("No media supported for ICE candidate\n");

	//Délègue au flux RTP (parse + éventuelle reconfiguration de la cible d'envoi)
	return rtp->AddICECandidate(candidate);
}

int Endpoint::ArmRTPTimeout(MediaFrame::Type media,DWORD timeoutMs, MediaFrame::MediaRole role)
{
	//Récupère le flux RTP concerné (audio/vidéo/texte)
	RTPEndpoint* rtp = GetRTPEndpoint(media, role);

	//Check
	if (!rtp)
		return Error("No media supported for RTP timeout arming\n");

	//Arme/désarme le watchdog d'inactivité (gap 5)
	rtp->ArmRTPTimeout(timeoutMs);
	return 1;
}

int Endpoint::StopSending(MediaFrame::Type media, MediaFrame::MediaRole role)
{
	//Get rtp enpoint for media
	std::shared_ptr<Port> p = GetPort(media, role);

	//Check
	if (!p)
		//Init it
		return Error("No media supported");
	
	//Stop sending for a while
	return p->StopSending();
}

int Endpoint::StartReceiving(MediaFrame::Type media,RTPMap& rtpMap, MediaFrame::MediaRole role,
                             const std::map<int,std::string>* offerFmtp)
{
	Log("-StartReceiving endpoint [name:%ls,media:%s]\n",name.c_str(),MediaFrame::TypeToString(media));

	//Get rtp enpoint for media
	std::shared_ptr<Port> p = GetPort(media, role);

	//Check (avant GetTransport : media non supporté = port NULL)
	if (!p)
		//Init it
		return Error("No media supported");

	switch(p->GetTransport())
	{
		case MediaFrame::RTP:
		{
			RTPEndpoint* rtp = GetRTPEndpoint(media, role);
			//Set map for RTP
			if ( rtp )
			{
				//La session RTP trace ses propres incidents (paquet au payload
				//type non négocié, NAT, crypto) depuis un thread de réception,
				//loin de toute trace de contrôle : sans le nom de la patte, ces
				//lignes ne se rattachent à aucun appel — et un B2BUA en a deux.
				rtp->SetLabel(name);
				//Re-signalisation offer/answer : arrêter la réception AVANT de
				//changer la map (SetReceivingRTPMap fait delete/new sur rtpMapIn,
				//course avec le thread RX) ; StartReceiving redémarre ensuite
				//avec la map négociée et rend le même port local.
				if (rtp->IsReceiving())
					rtp->StopReceiving();
				//Négociation phase 4 : filtre la map proposée selon les codecs
				//réellement supportés (décision D) et mémorise le fmtp local
				//(params seuls) pour le retour XML-RPC enrichi (§5.2). Le fmtp de
				//l'offre (P8a), quand le contrôleur l'a fourni, est relayé par PT.
				RTPMap accepted;
				p->NegotiateReceiving(rtpMap, accepted, offerFmtp);
				rtp->SetReceivingRTPMap(accepted);
			}
			break;
		}
			
		case MediaFrame::WS:
		{
			std::shared_ptr<WSEndpoint> wsp = std::dynamic_pointer_cast<WSEndpoint>(p);
			Log("-StartReceiving WS endpoint\n");
			for (RTPMap::iterator it = rtpMap.begin(); it!=rtpMap.end(); ++it)
			{
				//Is it our codec
				if (it->second== TextCodec::T140RED)
				{
					wsp->SetUseRed(true);
				}
				
				//Is it our codec
				if (it->second==TextCodec::T140)
				{
					//Set it
					wsp->SetPrimaryPayloadType(it->first);
					//and we are done
					continue;
				}
			}
			
			break;
		}
		
		case MediaFrame::SCTP:
		{
			//Aucun payload type ne voyage sur un data channel : la rtpMap ne dit
			//rien de CE transport. Elle dit en revanche ce que la jambe pontee
			//attend, T140 ou T140RED, et c'est nous qui le produisons — meme
			//lecture que le cas WS.
			DCEndpoint* dcp = dynamic_cast<DCEndpoint*>(p.get());

			if (!dcp)
				return Error("Port declares SCTP but is not a data channel.\n");

			Log("-StartReceiving data channel endpoint\n");

			for (RTPMap::iterator it = rtpMap.begin(); it!=rtpMap.end(); ++it)
			{
				if (it->second == TextCodec::T140RED)
					dcp->SetUseRed(true);

				if (it->second == TextCodec::T140)
					dcp->SetPrimaryPayloadType(it->first);
			}

			break;
		}

		default:
			Error(" Protocol not supported. \n");
			return -1;
	}

	//Start
	if (!p->StartReceiving())
		//Exit
		return Error("Error starting receiving media");

	//Return port
	return p->GetLocalMediaPort();
}

int Endpoint::StopReceiving(MediaFrame::Type media, MediaFrame::MediaRole role)
{
	//Get rtp enpoint for media
	std::shared_ptr<Port> p = GetPort(media, role);

	//Check
	if (!p)
		//Init it
		return Error("No media supported");
	//Start
	return p->StopReceiving();
}

//Attach
int Endpoint::Attach(MediaFrame::Type media, MediaFrame::MediaRole role, const std::shared_ptr<Joinable> & join)
{
	Log("-Endpoint attaching [media:%s]\n",MediaFrame::TypeToString(media));

	//Get rtp enpoint for media
	std::shared_ptr<Port> p = GetPort(media, role);

	//Check
	if (!p)
		//Init it
		return Error("No media supported");
	
	p->Attach(join);
	
	return 1;
}

int Endpoint::Detach(MediaFrame::Type media, MediaFrame::MediaRole role)
{
	Log("-Endpoint detaching [media:%s]\n",MediaFrame::TypeToString(media));

	std::shared_ptr<Port> p = GetPort(media, role);

	//Check
	if (! p)
		//Init it
		return Error("No media supported");

	return p->Detach();
}

std::shared_ptr<Joinable> Endpoint::GetJoinable(MediaFrame::Type media, MediaFrame::MediaRole role)
{
	Log("<Endpoint GetJoinable [media:%s]\n",MediaFrame::TypeToString(media));

	std::shared_ptr<Port> p = GetPort(media, role);

	//Check
	if (!p)
	{
		//Init it
		Error("This media or role is not supported\n");
		return nullptr;
	}

	//Le Port est déjà détenu par shared_ptr (Endpoint::ports[]) : on rend une vue
	//Joinable partageant sa propriété (C-13, lien A).
	return std::static_pointer_cast<Joinable>(p);

}

int Endpoint::GetNegotiatedFmtp(MediaFrame::Type media, MediaFrame::MediaRole role, std::map<int,std::string>& out)
{
	std::shared_ptr<Port> p = GetPort(media, role);

	//Check
	if (!p)
		return Error("No media supported");

	//Copie le fmtp mémorisé lors du dernier StartReceiving (phase 4).
	out = p->GetNegotiatedFmtp();
	return 1;
}


int Endpoint::RequestUpdate(MediaFrame::Type media, MediaFrame::MediaRole role)
{
	RTPEndpoint* rtp = GetRTPEndpoint(media, role);

	//Check
	if (rtp) return rtp->RequestUpdate();

	return Error("Unknown media [%d]\n",media);
}

int Endpoint::SetLocalCryptoSDES(MediaFrame::Type media,const char* suite, const char* key, MediaFrame::MediaRole role)
{
	RTPEndpoint* rtp = GetRTPEndpoint(media, role);

	//Check
	if (rtp) return rtp->SetLocalCryptoSDES(suite,key);
	
	return Error("Unknown media [%d]\n",media);
}

int Endpoint::SetRemoteCryptoSDES(MediaFrame::Type media,const char* suite, const char* key, MediaFrame::MediaRole role)
{
	RTPEndpoint* rtp = GetRTPEndpoint(media, role);

	if (rtp) return rtp->SetRemoteCryptoSDES(suite,key);
	
	return Error("Unknown media [%d]\n",media);
}

int Endpoint::SetRemoteCryptoDTLS(MediaFrame::Type media,const char *setup,const char *hash,const char *fingerprint, MediaFrame::MediaRole role)
{
	RTPEndpoint* rtp = GetRTPEndpoint(media, role);

	if (rtp) return rtp->SetRemoteCryptoDTLS(setup,hash,fingerprint);
	
	return Error("Unknown media [%d]\n",media);
	//OK
	return 1;
}

int Endpoint::SetLocalSTUNCredentials(MediaFrame::Type media,const char* username, const char* pwd, MediaFrame::MediaRole role)
{
	RTPEndpoint* rtp = GetRTPEndpoint(media, role);

	if (rtp) return rtp->SetLocalSTUNCredentials(username,pwd);
	
	return Error("Unknown media [%d]\n",media);
}

int Endpoint::SetRTPProperties(MediaFrame::Type media,const Properties& properties, MediaFrame::MediaRole role)
{
	std::shared_ptr<Port> p = GetPort(media, role);
	RTPEndpoint* rtp = GetRTPEndpoint(media, role);

	//Route les clés codec.* vers le stockage du négociateur (phase 4, §4.3).
	//RTPSession les ignore ; on les capte ici pour dériver le fmtp local.
	if (p)
		p->StoreCodecProperties(properties);

	//Les clés transport continuent vers RTPSession (qui ignore codec.*).
	if (rtp) return rtp->SetProperties(properties);

	return Error("Unknown media [%d]\n",media);
}

int Endpoint::SetRTPTsTransparency(MediaFrame::Type media, bool transparency, MediaFrame::MediaRole role)
{
	RTPEndpoint* rtp = GetRTPEndpoint(media, role);

	if (rtp)
	{
		rtp->SetTsTransparency(transparency);
		return 1;
	}
	
	return Error("Unknown media [%d] - cannot set transparency\n",media);
}

int Endpoint::SetRemoteSTUNCredentials(MediaFrame::Type media,const char* username, const char* pwd, MediaFrame::MediaRole role)
{
	RTPEndpoint* rtp = GetRTPEndpoint(media, role);

	if (rtp) return rtp->SetRemoteSTUNCredentials(username,pwd);
	
	return Error("Unknown media [%d]\n",media);
}

/************************
* SetupDataChannel
*	Ce que le serveur sait de lui-même, c'est à lui qu'on le demande : le
*	`a=sctp-port` et le `a=max-message-size` que le contrôleur publie sortent
*	d'ici, pas d'une constante recopiée de son côté.
*************************/
int Endpoint::SetupDataChannel(MediaFrame::Type media,WORD remoteSCTPPort,
			       WORD& localSCTPPort,DWORD& maxMessageSize,int& streamId,
			       MediaFrame::MediaRole role)
{
	std::shared_ptr<Port> p = GetPort(media, role);

	if (!p)
		return Error("No media supported for data channel setup\n");

	DCEndpoint* dcp = dynamic_cast<DCEndpoint*>(p.get());

	if (!dcp)
		return Error("Media %s is not carried by a data channel, "
			     "call ConfigureMediaConnection with proto SCTP first\n",
			     MediaFrame::TypeToString(media));

	dcp->SetRemoteSCTPPort(remoteSCTPPort);

	localSCTPPort  = dcp->GetLocalSCTPPort();
	maxMessageSize = dcp->GetMaxMessageSize();
	streamId       = dcp->GetStreamId();

	Log("-SetupDataChannel [media:%s,remote sctp-port:%d] -> [local:%d,max:%u,stream:%d]\n",
		MediaFrame::TypeToString(media),remoteSCTPPort,localSCTPPort,maxMessageSize,streamId);

	return 1;
}

int Endpoint::onNewMediaConnection(MediaFrame::Type media, MediaFrame::MediaRole role,
	                           MediaFrame::MediaProtocol transp, WebSocket * ws )
{
    std::shared_ptr<Port> p = GetPort(media, role);

    if (!p)
        return Error("Invalid media %d / role %d parameters\n", media, role );
    
    if ( p && p->GetTransport() != MediaFrame::WS )
    {
		// Previous port was not a web socket
		Log("Endpoint: replacing port transport=%d for %s by WebSocket\n",
			p->GetTransport(), MediaFrame::TypeToString(media) );

		p->End();
		
		std::shared_ptr<Port> wsp = std::shared_ptr<Port>(new WSEndpoint(media));
		SetPort(media, role, wsp);

		ws->Accept( std::weak_ptr<WSEndpoint>(std::dynamic_pointer_cast<WSEndpoint>(wsp)) );
		return 1;
    }
    else
    {
        // Previous port WAs already a using websocket
		Log("Endpoint: Accepting WebSocket connection for media %s\n",
			 MediaFrame::TypeToString(media) );
		std::shared_ptr<WSEndpoint> wsp = std::dynamic_pointer_cast<WSEndpoint>(p);
		ws->Accept( std::weak_ptr<WSEndpoint>(wsp) );
		return 1;
    }
}

int Endpoint::Port::Attach(const std::shared_ptr<Joinable> & join)
{
    //Déjà attaché à cette même source ?
    if (join == joined.lock())
    {
	return 1;
    }

    //Store new one (lien retour non possédant)
    joined = join;
     //If it is not null
    if (join)
    {
	//Join to the new one
	    join->AddListener((RTPEndpoint*) this);
	    //Phase 5 : si la négociation a déjà eu lieu, le producteur qui vient
	    //d'être attaché doit recevoir ses bornes — l'ordre attach/négociation
	    //est libre côté contrôleur.
	    PushNegotiatedProps();
    }

    //OK
    return 1;
}

int Endpoint::Port::Detach()
{
        //Detach if joined — lock() : ne déréférence pas si la source a disparu
	if (std::shared_ptr<Joinable> j = joined.lock())
		//Remove ourself as listeners
		j->RemoveListener( (RTPEndpoint*) this);
	//Not joined anymore
	joined.reset();
	return 1;
}

void Endpoint::Port::StoreCodecProperties(const Properties& properties)
{
	//Même convention que le MCU (VideoStream::SetRTPProperties) : on ne garde que
	//les clés « codec.<codec>.<param> » et on retire le préfixe « codec. » pour
	//obtenir « <codec>.<param> » (ex. h264.profile-level-id), forme attendue par
	//les générateurs de fmtp de la phase 2 (*Encoder::GetFmtpParams).
	for (Properties::const_iterator it=properties.begin(); it!=properties.end(); ++it)
	{
		if (it->first.compare(0, 6, "codec.")==0)
		{
			std::string key = it->first.substr(6);
			codecProperties[key] = it->second;
		}
	}
}

void Endpoint::Port::NegotiateReceiving(const RTPMap& proposed, RTPMap& acceptedOut,
                                        const std::map<int,std::string>* offerFmtp)
{
	//Repart d'un état propre à chaque (re)négociation.
	acceptedOut.clear();
	negotiatedFmtp.clear();
	negotiatedProps.clear();
	negotiatedCodecs.clear();
	negotiatedByCodec.clear();

	//RTPMap (BYTE,BYTE) -> map<int,int> attendue par le négociateur (agnostique
	//du RTPMap MCU, cf. phase 3).
	std::map<int,int> in;
	for (RTPMap::const_iterator it=proposed.begin(); it!=proposed.end(); ++it)
		in[it->first] = it->second;

	//Le fmtp DISTANT vit dans le même conteneur que les props locales : StoreCodecProperties
	//range les clés "codec.<x>.*" débarrassées de leur préfixe, donc le "codec.h264.fmtp"
	//envoyé par le contrôleur (§5.3 nego_fmtp.md, décision C) y est sous "h264.fmtp". On
	//part donc de codecProperties : le négociateur y lit notre intention ET ce que le pair
	//a déclaré, chacun sous sa propre clé.
	//
	//P8a : quand le contrôleur a fourni la struct `offer` d'EndpointStartReceiving, son
	//fmtp est posé PAR-DESSUS en clés "pt.<pt>.fmtp" — la clé que RemoteParamsFor lit en
	//premier. C'est ce qui rend la résolution par payload type : une offre navigateur
	//énumère le même H.264 sous six ou sept PT pour décrire autant de couples
	//(profil, packetization-mode), et le canal par nom de codec les écraserait en un
	//seul (RFC 6184 §8.2.2 — le même collapse corrigé côté API MCU le 2026-08-06).
	//Un fmtp portant un PT que l'offre ne propose pas est ignoré.
	Properties remoteFmtp = codecProperties;
	if (offerFmtp)
	{
		for (std::map<int,std::string>::const_iterator it=offerFmtp->begin(); it!=offerFmtp->end(); ++it)
		{
			if (in.find(it->first) == in.end())
				continue;

			char key[32];
			snprintf(key,sizeof(key),"pt.%d.fmtp",it->first);
			remoteFmtp[key] = it->second;
		}
	}

	NegotiationResult result;
	if (!CodecNegotiator::Negotiate(type, in, codecProperties, &remoteFmtp, result))
	{
		//Média non négociable (ne devrait pas arriver pour audio/vidéo/texte) :
		//on retombe sur la map proposée telle quelle (comportement historique).
		acceptedOut = proposed;
		return;
	}

	//Reconstruit la RTPMap acceptée (sous-ensemble filtré, décision D).
	for (std::map<int,int>::const_iterator it=result.acceptedMap.begin(); it!=result.acceptedMap.end(); ++it)
		acceptedOut[(BYTE)it->first] = (BYTE)it->second;

	//Mémorise le fmtp par PT et les effectiveProps (réservées à l'encodeur
	//d'émission, phase 5). Contrat XML-RPC (§5.2) : TOUT PT accepté est présent,
	//y compris les codecs SANS fmtp (valeur = chaîne vide "" — PCMU, T140,
	//telephone-event sans plage…). La présence de la clé signale « accepté » ;
	//l'absence signale « filtré/non supporté » (result.codecs ne contient que
	//les codecs retenus). C'est le contrôleur SIP qui déduit les PT acceptés de
	//cette struct, la distinction accepté-sans-fmtp / rejeté doit donc être nette.
	std::set<BYTE> amrOctetAligned;
	for (std::vector<NegotiatedCodec>::const_iterator it=result.codecs.begin(); it!=result.codecs.end(); ++it)
	{
		if ((it->codec==AudioCodec::AMR || it->codec==AudioCodec::AMRWB) &&
		    AMRPayload::OctetAligned(ParseFmtpParams(it->fmtp)))
			amrOctetAligned.insert((BYTE)it->payloadType);
		negotiatedFmtp[it->payloadType] = it->fmtp;
		negotiatedProps[it->payloadType] = it->effectiveProps;
		negotiatedCodecs[it->payloadType] = it->codec;
		//Phase 5 : bornes d'émission par CODE CODEC — le premier PT accepté du
		//codec, c.-à-d. le premier dans l'ordre de l'offre, qui est aussi le PT
		//primaire qu'un contrôleur délégué garde dans sa send map. StartSending
		//affine ensuite avec le PT réellement émis (RefineNegotiatedForSending).
		if (negotiatedByCodec.find(it->codec) == negotiatedByCodec.end())
			negotiatedByCodec[it->codec] = it->effectiveProps;
	}

	if (RTPEndpoint* rtp = dynamic_cast<RTPEndpoint*>(this))
		rtp->SetAMROctetAligned(amrOctetAligned);

	//Un producteur peut déjà être attaché (re-INVITE, ou attach avant
	//StartReceiving) : lui pousser les bornes tout de suite.
	PushNegotiatedProps();
}

//Phase 5 (nego_fmtp §6.3) : le PT d'émission est celui de la send map, et c'est
//lui qui désigne l'entrée de negotiatedProps qui borne l'encodeur — sur une offre
//navigateur le même H.264 arrive sous plusieurs PT décrivant des couples
//(profil, packetization-mode) différents, et émettre avec le profil d'un autre PT
//est un flux dont le SPS contredit le payload type qui le porte.
void Endpoint::Port::RefineNegotiatedForSending(const RTPMap& sendingMap)
{
	for (RTPMap::const_iterator it=sendingMap.begin(); it!=sendingMap.end(); ++it)
	{
		std::map<int,Properties>::const_iterator itProps = negotiatedProps.find(it->first);
		std::map<int,int>::const_iterator itCodec = negotiatedCodecs.find(it->first);

		//L'affinage exige la correspondance exacte (même PT, même codec dans les
		//deux maps) : sans elle, le premier-PT-du-codec de la négociation reste.
		if (itProps != negotiatedProps.end() &&
		    itCodec != negotiatedCodecs.end() && itCodec->second == (int)it->second)
			negotiatedByCodec[itCodec->second] = itProps->second;
	}

	PushNegotiatedProps();
}

void Endpoint::Port::PushNegotiatedProps()
{
	//Rien de négocié = rien à pousser : on n'écrase pas les bornes qu'une autre
	//patte aurait posées sur un producteur partagé (cf. Joinable.h).
	if (negotiatedByCodec.empty())
		return;

	if (std::shared_ptr<Joinable> j = joined.lock())
		j->SetNegotiatedCodecProperties(negotiatedByCodec);
}

int Endpoint::Port::GetLocalMediaPort()
{
	switch(proto)
	{
		//Un data channel a un port UDP comme n'importe quelle jambe RTP : c'est
		//celui-la que StartReceiving rend au controleur, et que le `m=application`
		//porte.
		case MediaFrame::RTP:
		case MediaFrame::SCTP:
		{
			RTPEndpoint* rtp = dynamic_cast<RTPEndpoint*>(this);
			return rtp ? rtp->GetLocalPort() : -1;
		}
			
		case MediaFrame::WS:
		{
			WSEndpoint * wsp = ( WSEndpoint * ) (this);
			//Une jambe CLIENTE n'a pas d'URL locale : rendre le port d'écoute
			//du serveur serait annoncer une adresse où personne n'entrera pour
			//cette jambe — la duplication d'adresse que
			//NETWORK-CONFIGURATION.md interdit (§4.7 du SPEC WS-CLIENT).
			//L'appelant qui veut la cible demande GetMediaCandidates.
			if (wsp->IsClientMode())
			{
				Error("Port is an outgoing WebSocket leg (%s): no local port.\n",
				      wsp->GetRemoteUrl().c_str());
				return -1;
			}
			return wsp->GetLocalPort();
		}

		default:
			Error(" Protocol not supported. \n");
			return -1;
	}
}

char* Endpoint::Port::GetLocalMediaHost()
{
	switch(proto)
	{
		case MediaFrame::WS:
		{
			WSEndpoint * wsp = ( WSEndpoint * ) (this);
			//Jambe cliente : pas d'hôte local à publier (cf. GetLocalMediaPort).
			if (wsp->IsClientMode())
				return NULL;
			return wsp->GetLocalHost();
		}

		//Un port RTP n'a pas d'hôte à lui : l'adresse annoncée est un réglage
		//GLOBAL du serveur (--public-ip, sinon auto-détectée), que l'appelant a
		//déjà lu par RTPSession::GetAnnouncedIp(). NULL n'est donc pas un échec,
		//c'est la réponse — GetMediaCandidates le lit exactement comme tel
		//(`if (wshost) host=wshost;`).
		//Le `default` en tenait lieu, et journalisait une ERR : « Protocol 0 not
		//supported » sortait à CHAQUE GetMediaCandidates d'un média RTP, c'est-à-
		//dire sur le chemin nominal de tout appel, pour une valeur de retour dont
		//l'appelant n'attendait rien.
		//Idem pour un data channel : son adresse annoncee est celle du serveur.
		case MediaFrame::RTP:
		case MediaFrame::SCTP:
			return NULL;

		default:
			Error(" Protocol %i  not supported. \n",proto);
			return NULL;
	}
}


int Endpoint::ConfigureMediaConnection( MediaFrame::Type media, MediaFrame::MediaRole role, 
				        MediaFrame::MediaProtocol proto, const char * expectedPayload )
{
	std::shared_ptr<Port> p = GetPort(media, role);
	
	if (p != NULL)
	{
	    if ( p->GetTransport() != proto )
	    {
			std::shared_ptr<Port> p2;
			
			switch(proto)
			{
				case MediaFrame::WS:
					//WSEndpoint lève une exception que personne n'attrape pour
					//tout autre média : refuser ici, pas tuer le processus.
					if (media != MediaFrame::Text)
						return Error("WebSocket only carries text.\n");
					Log("Recreating WSEndpoint for media %s\n", MediaFrame::TypeToString(media) );
					p2 = std::shared_ptr<Port>(new WSEndpoint(media));
				    break;
				
				case MediaFrame::SCTP:
					//Un data channel WebRTC : la jambe reste ICE + DTLS + UDP,
					//seul change ce qui voyage dedans (docs/conception/T140-DC).
					if (media != MediaFrame::Text)
						return Error("Data channel only carries text.\n");
					Log("Recreating DCEndpoint for media %s\n", MediaFrame::TypeToString(media) );
					p2 = std::shared_ptr<Port>(new DCEndpoint(media));
					break;

				case MediaFrame::RTP:
					Log("Recreating RTPEndpoint for media %s\n", MediaFrame::TypeToString(media) );
					//Avec son rôle : sans lui, un port SLIDES recréé se déclarait MAIN
					//dans ses événements.
					p2 = std::shared_ptr<Port>(new RTPEndpoint(media, role));
					break;
				
				default:
					return Error("Transport not supported.\n");
			}
			
			//Le groupe se pose AVANT tout Init du nouveau port, comme dans
			//Endpoint::Init : SetPollGroup est refuse ensuite. En BUNDLE, le
			//port se joint a la porteuse, qui ne peut pas etre remplacee.
			if ( bundle && media == MediaFrame::Audio )
				return Error("The audio leg carries the BUNDLE transport, it cannot be replaced.\n");
			PreparePort(p2,media);
			//L'endpoint est initialisé dès EndpointCreate : son remplaçant doit
			//l'être aussi, sinon StartReceiving le refuse.
			if (p2->Init() < 0)
				return Error("Cannot open the port of the new transport.\n");

			p2->SwitchJoin(p);
			SetPort(media, role, p2);
			
			return 1;
	    }
	    else
	    {
	        // Already using the right protool
			Log("Already using the right protocol %s\n",MediaFrame::ProtocolToString(proto) );
			return 1;
	    }
	}
	else
	{
		return Error("Invalid media / role.\n");
	}
}

int Endpoint::ConnectMediaConnection( MediaFrame::Type media, MediaFrame::MediaRole role,
				      const char * url )
{
	if (!url || !*url)
		return Error("ConnectMediaConnection: no url given.\n");

	//Le texte seul : « jouer le navigateur » ne concerne que ce canal, l'audio et
	//la vidéo restent en RTP (§8 du SPEC).
	if (media != MediaFrame::Text)
		return Error("ConnectMediaConnection: only text can be carried over an outgoing WebSocket.\n");

	//Un port WS existe déjà ? Sinon le créer, comme ConfigureMediaConnection —
	//mais SANS token : personne n'entrera par notre serveur pour cette jambe.
	std::shared_ptr<Port> p = GetPort(media, role);
	if (!p)
		return Error("ConnectMediaConnection: invalid media=%d, role=%d.\n", media, role);

	if ( p->GetTransport() != MediaFrame::WS )
	{
		if (!ConfigureMediaConnection(media, role, MediaFrame::WS, NULL))
			return Error("ConnectMediaConnection: cannot switch port to WebSocket.\n");

		p = GetPort(media, role);
	}

	std::shared_ptr<WSEndpoint> wsp = std::dynamic_pointer_cast<WSEndpoint>(p);
	if (!wsp)
		return Error("ConnectMediaConnection: port is not a WebSocket endpoint.\n");

	return wsp->Connect(url);
}


bool Endpoint::SetAddressProfile(MediaFrame::Type media, const char* profile, std::string& error,
                                 MediaFrame::MediaRole role)
{
	//Rien demandé : profil par défaut, comportement d'un contrôleur qui ignore
	//cette notion.
	if (!profile || !*profile)
		return true;

	std::shared_ptr<Port> p = GetPort(media, role);

	if (!p)
	{
		error = "media inconnu pour cet endpoint";
		return false;
	}

	//A port with no RTP session has no address of its own: a WebSocket port
	//(text over WS) listens on the server-wide listener, set once at startup by
	//--websocket-host/--websocket-port, and that host is the one GetMediaCandidates
	//gives precedence to. So there is nothing for a profile to apply here: accept
	//it and do nothing. Refusing it killed the text section of every call, since
	//the contract has the controller put the SAME profile on every port of the leg
	//(docs/JSR-309-API.md §6.7 bis).
	RTPEndpoint* rtp = GetRTPEndpoint(media, role);

	if (!rtp)
		return true;

	return rtp->SetAddressProfile(profile,error);
}

char* Endpoint::GetMediaCandidates( MediaFrame::MediaProtocol protocol , MediaFrame::Type media, MediaFrame::MediaRole role ) 
{
	//Aucun tampon de taille fixe ici. `host` peut venir de --websocket-host, une
	//chaîne libre jamais validée : toute borne choisie d'avance serait un pari.
	//L'URL se compose donc dans un std::string, qui ne peut ni déborder ni
	//tronquer, et le strdup final honore le contrat de sortie (l'appelant fait
	//free(), cf. xmlrpcjsr309.cpp GetMediaCandidates).
	//L'historique : un `char url[50]` rempli par sprintf, qui débordait la pile
	//sur un simple nom de domaine un peu long.
	//Réglage global du serveur (--public-ip, sinon auto-détectée) : l'adresse
	//annoncée n'est plus redérivée ici à chaque appel, et elle est désormais
	//corrigeable derrière un NAT.
	const char* host = RTPSession::GetAnnouncedIp();
	bool addrfound = (host && *host);

	if (addrfound)
	{
		int port = 0;
		char* wshost = NULL;
		std::shared_ptr<Port> p =  GetPort(media, role);
		
		if ( p == NULL)
		{
			Error("No such media %s", MediaFrame::TypeToString(media));
			return NULL;
		}
		
		if ( p->GetTransport() != protocol )
		{
			Error ("Media is configured with protocol %s. Cannot get media candidate for protocol %s.\n",MediaFrame::ProtocolToString( p->GetTransport()), MediaFrame::ProtocolToString( protocol));
			return NULL;
		}
		
		//Jambe WebSocket CLIENTE : ce qu'il y a à publier, c'est la cible que le
		//contrôleur nous a donnée — il n'y a pas d'URL locale, et l'adresse
		//d'écoute serait fausse (§4.7 du SPEC WS-CLIENT). Avant GetLocalMediaPort,
		//qui refuse précisément pour cette raison.
		if ( protocol == MediaFrame::WS )
		{
			std::shared_ptr<WSEndpoint> wsp = std::dynamic_pointer_cast<WSEndpoint>(p);
			if (wsp && wsp->IsClientMode())
				return strdup(wsp->GetRemoteUrl().c_str());
		}

		port 	= p->GetLocalMediaPort();
		wshost	= p->GetLocalMediaHost();

		if ( port == -1)
			return NULL;
		
		if (wshost)
			host=wshost;
			
		//Le SCHÉMA, et non le nom du protocole : sur WS, TLS est activé sur le
		//MÊME port (--websocket-secure), donc le contrôleur SIP ne peut pas le
		//déduire du port ni du protocole — et c'est lui qui publie cette URL dans
		//son SDP. `ProtocolToString(WS)` rend toujours "ws" ; ici nous rendons
		//"wss" quand nous écoutons réellement en TLS (§4.2 de
		//jsr309_text_over_wss.md).
		const char* scheme = MediaFrame::ProtocolToString( protocol );
		if ( protocol == MediaFrame::WS && WSEndpoint::IsLocalSecure() )
			scheme = "wss";

		//RFC 3986 §3.2.2 : dans une URL, un littéral IPv6 s'écrit ENTRE
		//CROCHETS — sans eux le « : » du port est indissociable de l'adresse,
		//et l'URL publiée dans le SDP est inexploitable. `host` peut aussi être
		//un nom (--websocket-host) : on n'encadre donc que ce qui se parse
		//comme une adresse v6. La règle vaut pour les URL SEULEMENT : jamais
		//dans un `c=` ni un `a=candidate:`, où les champs sont séparés par des
		//espaces et l'ambiguïté n'existe pas.
		//Adresse du PROFIL de cette jambe si elle en a un — la même que
		//l'adresse annoncée globale tant que le contrôleur n'en demande pas
		//d'autre, celle du profil sinon (NATée s'il y a lieu). Une seule source
		//pour les deux API de contrôle, comme depuis --public-ip.
		std::string profileHost;
		if (RTPEndpoint* rtp = GetRTPEndpoint(media, role))
		{
			const IPAddress addr = rtp->GetAnnouncedAddress();
			if (addr.IsSet() && !wshost)
			{
				profileHost = addr.ToString();
				host = profileHost.c_str();
			}
		}

		const IPAddress hostAddr = IPAddress::Parse(host);
		const std::string authority = hostAddr.IsV6() ? hostAddr.ToUrlString() : std::string(host);

		std::string url = std::string(scheme) + "://" + authority;
		if (port > 0)
			url += ":" + std::to_string(port);

		Log("urL = %s\n", url.c_str());
		return strdup(url.c_str());
	}
	else	
	{
		Error("No address found. \n");
		return NULL;
	}
}


int Endpoint::Port::SwitchJoin(std::shared_ptr<Port> oldPort)
{
    if (oldPort)
	{
	    CopyEventContext(*oldPort);
	    if (std::shared_ptr<Joinable> oldJoined = oldPort->joined.lock())
	    {
		oldPort->Detach();
		Attach(oldJoined);
	    }
	}
	return 0;
}


Endpoint::Port::~Port()
{
	Detach();
}


int Endpoint::SetEventContextId( MediaFrame::Type media, MediaFrame::MediaRole role, int ctxId )
{
	std::shared_ptr<Port> p = GetPort(media, role);
	if (p)
		p->SetEventContextId(ctxId);
	return 0;
}

 int  Endpoint::SetEventHandler( MediaFrame::Type media, MediaFrame::MediaRole role, int sessionId,	JSR309Manager* jsrManager)
 {
	std::shared_ptr<Port> p = GetPort(media, role);
	if (p)
		p->SetEventHandler(sessionId,jsrManager);
	return 0;
 }


const Endpoint::Statistics * Endpoint::GetStatistics()
{
    stats.clear();

    for (int i=0; i<3; i++)
    {
        MediaFrame::Type m = (MediaFrame::Type) i;
        
		RTPEndpoint * rtp = GetRTPEndpoint(m, MediaFrame::VIDEO_MAIN);
        if ( rtp )
        {
            MediaStatistics statsport;

            rtp->GetStatistics(0, statsport);
            stats[ MediaFrame::TypeToString(m) ] = statsport;
        }
    }
    return &stats;
}

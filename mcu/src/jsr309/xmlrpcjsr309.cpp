#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xmlhandler.h"
#include "addressprofiles.h"
#include "JSR309Manager.h"
#include "MediaSession.h"
#include "medkit/codecs.h"
#include "amf.h"
#include "dtls.h"
#include "AudioTranscoder.h"
#include "rtpsession.h"


xmlrpc_value* EventQueueCreate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser nameParser;
        JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	//Create the event queue
	int queueId = jsr->CreateEventQueue();

	//Si error
	if (!queueId>0)
		return xmlerror(env,"Could not create event queue");

	//Construit le chemin source (long-poll/SSE) de la file : "/events/jsr309/<queueId>".
	//Évite au client (elixip) de coder ce chemin en dur — gap 6.
	char sourceName[256];
	snprintf(sourceName,sizeof(sourceName),"%s/%d",JSR309_EVENTS_PREFIX,queueId);

	//Devolvemos el resultado : {queueId, sourceName}
	return xmlok(env,xmlrpc_build_value(env,"(is)",queueId,sourceName));
}

xmlrpc_value* EventQueueDelete(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	 //Parseamos
	int queueId;
	xmlrpc_parse_value(env, param_array, "(i)", &queueId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Delete event queue
	if (!jsr->DeleteEventQueue(queueId))
		return xmlerror(env,"Event queue does not exist\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* MediaSessionCreate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser nameParser;
        JSR309Manager *jsr = (JSR309Manager*)user_data;

	 //Parseamos
	char *str;
	int queueId;
        xmlrpc_parse_value(env, param_array, "(si)", &str,&queueId);

	//Aucun format n'a pris : les sorties du parse sont NON INITIALISEES, et les
	//lire est ce qui suit immediatement. Sans cette garde on suivait des
	//pointeurs sauvages, puis on construisait la reponse sur un env en faute —
	//ce qui ASSERE dans xmlrpc-c et abort() le processus (recette 2026-09-02).
	if (env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Parse string
	nameParser.Parse((BYTE*)str,strlen(str));

	//Creamos la sessionerencia
	int sessionId = jsr->CreateMediaSession(nameParser.GetWString(),queueId);

	//Si error
	if (!sessionId>0)
		return xmlerror(env,"Could not create session");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",sessionId));
}

xmlrpc_value* MediaSessionDelete(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	 //Parseamos
	int sessionId;
	xmlrpc_parse_value(env, param_array, "(i)", &sessionId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Delete sessionerence
	if (!jsr->DeleteMediaSession(sessionId))
		return xmlerror(env,"Session does not exist");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* PlayerCreate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	char *str;
	xmlrpc_parse_value(env, param_array, "(is)", &sessionId, &str);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Parse string
	parser.Parse((BYTE*)str,strlen(str));

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Create player
	int playerId = session->PlayerCreate(parser.GetWString());
	
	std::shared_ptr<Player> pl = session->GetPlayer(playerId);

	if (pl != NULL)
	{
		pl->SetEventHandler(MediaFrame::Video,sessionId,jsr);
	}
	
	

	//Salimos
	if(playerId<0)
		return xmlerror(env,"Could not set input token for media bridge\n");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",playerId));
}

xmlrpc_value* PlayerDelete(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int playerId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId, &playerId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->PlayerDelete(playerId);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not delete player\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* PlayerOpen(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int playerId;
	char *filename;
	xmlrpc_parse_value(env, param_array, "(iis)", &sessionId, &playerId,&filename);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->PlayerOpen(playerId,filename);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not open player\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* PlayerPlay(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int playerId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId, &playerId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->PlayerPlay(playerId);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not play player\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* PlayerSeek(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int playerId;
	int time;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId, &playerId,&time);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->PlayerSeek(playerId,time);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not seek player\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* PlayerStop(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int playerId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId,&playerId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->PlayerStop(playerId);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not stop player\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* PlayerClose(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int playerId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId,&playerId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->PlayerClose(playerId);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not stop player\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* RecorderCreate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	char *str;
	xmlrpc_parse_value(env, param_array, "(is)", &sessionId, &str);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Parse string
	parser.Parse((BYTE*)str,strlen(str));

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Create recorder
	int recorderId = session->RecorderCreate(parser.GetWString());


	//Salimos
	if(recorderId<0)
		return xmlerror(env,"Could not set input token for media bridge\n");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",recorderId));
}

xmlrpc_value* RecorderDelete(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int recorderId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId, &recorderId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->RecorderDelete(recorderId);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not delete recorder\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* RecorderRecord(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int recorderId;
	char *filename;
	int maxDuration = 0;
	int waitVideo = 1;
	int echoVideo = 0;

	//maxDuration (ms), waitVideo (0/1) et echoVideo (0/1) sont des 4e, 5e et 6e
	//arguments optionnels (rétrocompatibilité : les anciens clients n'envoient
	//que 3 arguments).
	if (xmlrpc_array_size(env, param_array) >= 6)
		xmlrpc_parse_value(env, param_array, "(iisiii)", &sessionId, &recorderId, &filename, &maxDuration, &waitVideo, &echoVideo);
	else if (xmlrpc_array_size(env, param_array) >= 5)
		xmlrpc_parse_value(env, param_array, "(iisii)", &sessionId, &recorderId, &filename, &maxDuration, &waitVideo);
	else if (xmlrpc_array_size(env, param_array) >= 4)
		xmlrpc_parse_value(env, param_array, "(iisi)", &sessionId, &recorderId, &filename, &maxDuration);
	else
		xmlrpc_parse_value(env, param_array, "(iis)", &sessionId, &recorderId, &filename);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->RecorderRecord(recorderId,filename,(DWORD)(maxDuration>0?maxDuration:0),waitVideo!=0,echoVideo!=0);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not play recorder\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* RecorderStop(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int recorderId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId,&recorderId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->RecorderStop(recorderId);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not stop recorder\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* RecorderAttachToEndpoint(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int recorderId;
	int endpointId;
	int media;
	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId,&recorderId,&endpointId,&media);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->RecorderAttachToEndpoint(recorderId,endpointId,(MediaFrame::Type)media);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* RecorderAttachToAudioMixerPort(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int recorderId;
	int mixerId;
	int portId;
	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId,&recorderId,&mixerId,&portId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->RecorderAttachToAudioMixerPort(recorderId,mixerId,portId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* RecorderAttachToVideoMixerPort(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int recorderId;
	int mixerId;
	int portId;
	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId,&recorderId,&mixerId,&portId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->RecorderAttachToVideoMixerPort(recorderId,mixerId,portId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* RecorderDettach(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int recorderId;
	int media;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId,&recorderId,&media);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->RecorderDettach(recorderId,(MediaFrame::Type)media);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

//Rôle facultatif des RPC qui visent une jambe (docs/JSR-309-API.md) : un
//argument de plus, en DERNIER, après la signature la plus longue du RPC. S'il
//est là, on le retire, et le handler lit `params` exactement comme il lisait
//`param_array`, replis de signature compris.
class TrailingRole
{
public:
	TrailingRole(xmlrpc_env* env, xmlrpc_value* params, int fullArity)
		: params(params), role(MediaFrame::VIDEO_MAIN), owned(false)
	{
		if (xmlrpc_array_size(env,params) != fullArity+1)
			return;

		xmlrpc_value* last = NULL;
		xmlrpc_array_read_item(env,params,fullArity,&last);
		if (!env->fault_occurred)
		{
			xmlrpc_read_int(env,last,&role);
			xmlrpc_DECREF(last);
		}

		xmlrpc_value* copy = env->fault_occurred ? NULL : xmlrpc_array_new(env);
		for (int i=0; copy && i<fullArity && !env->fault_occurred; ++i)
		{
			xmlrpc_value* item = NULL;
			xmlrpc_array_read_item(env,params,i,&item);
			if (env->fault_occurred)
				break;
			xmlrpc_array_append_item(env,copy,item);
			xmlrpc_DECREF(item);
		}

		if (env->fault_occurred)
		{
			//Un env en faute ferait avorter le parse qui suit : on le nettoie,
			//et le tableau trop long échoue comme n'importe quelle requête
			//mal formée.
			if (copy)
				xmlrpc_DECREF(copy);
			xmlrpc_env_clean(env);
			xmlrpc_env_init(env);
			role = MediaFrame::VIDEO_MAIN;
			return;
		}

		this->params = copy;
		owned = true;
	}

	~TrailingRole()
	{
		if (owned)
			xmlrpc_DECREF(params);
	}

	MediaFrame::MediaRole Role() const { return (MediaFrame::MediaRole)role; }

	xmlrpc_value* params;
private:
	int role;
	bool owned;
};

xmlrpc_value* EndpointCreate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	char *str;
	int audioSupported;
	int videoSupported;
	int textSupported;
	//BUNDLE (docs/JSR-309-API.md) : facultatif, en dernier.
	int bundle = 0;
	xmlrpc_parse_value(env, param_array, "(isbbbb)", &sessionId,&str,&audioSupported, &videoSupported, &textSupported, &bundle);

	if (env->fault_occurred)
	{
		xmlrpc_env_clean(env);
		xmlrpc_env_init(env);
		bundle = 0;
		xmlrpc_parse_value(env, param_array, "(isbbb)", &sessionId,&str,&audioSupported, &videoSupported, &textSupported);
	}


	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Parse string
	parser.Parse((BYTE*)str,strlen(str));

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int endpointId = session->EndpointCreate(parser.GetWString(),audioSupported,videoSupported,textSupported,bundle != 0);
	
	std::shared_ptr<Endpoint> ep = session->GetEndpoint(endpointId);

	if (ep != NULL)
	{
		if (audioSupported)
		{
			ep->SetEventHandler(MediaFrame::Audio, MediaFrame::VIDEO_MAIN,sessionId,jsr);
		}
		if (videoSupported)
		{
			ep->SetEventHandler(MediaFrame::Video, MediaFrame::VIDEO_MAIN,sessionId,jsr);
		}
		if(textSupported)
		{
			ep->SetEventHandler(MediaFrame::Text, MediaFrame::VIDEO_MAIN,sessionId,jsr);
		}
	}

	//Salimos
	if(endpointId<0)
		return xmlerror(env,"Could not set input token for media bridge\n");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",endpointId));
}

xmlrpc_value* EndpointCreateVideoStream(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	int sessionId;
	int endpointId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId,&endpointId);

	if(env->fault_occurred)
		return 0;

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	int role = session->EndpointCreateVideoStream(endpointId);

	if(!role)
		return xmlerror(env,"Error creating video stream");

	return xmlok(env,xmlrpc_build_value(env,"(i)",role));
}

xmlrpc_value* EndpointDeleteVideoStream(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	int sessionId;
	int endpointId;
	int role;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId,&endpointId,&role);

	if(env->fault_occurred)
		return 0;

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	if(!session->EndpointDeleteVideoStream(endpointId,(MediaFrame::MediaRole)role))
		return xmlerror(env,"Error");

	return xmlok(env);
}

xmlrpc_value* EndpointDelete(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int endpointId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId, &endpointId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->EndpointDelete(endpointId);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not delete endpoint\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointGetStatistics(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int endpointId;
        xmlrpc_parse_value(env, param_array, "(ii)", &sessionId, &endpointId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

        std::shared_ptr<Endpoint> ep = session->GetEndpoint(endpointId);


        if (ep == NULL)
        {
            return xmlerror(env,"Endpoint not found\n");
        }
	//Get statistics
	const Endpoint::Statistics * epStats = ep->GetStatistics();


	//Salimos
	if(!epStats)
		return xmlerror(env,"Participant not found");

	//Create array
	xmlrpc_value* arr = xmlrpc_array_new(env);

	//Process result
	for (Endpoint::Statistics::const_iterator it = epStats->begin(); it!=epStats->end(); ++it)
	{
		//Get media
		std::string media = it->first;
		//Get stats
		MediaStatistics stats = it->second;
		//Create array
		xmlrpc_value* val = xmlserialize(env, media.c_str(), &stats);
		//Add it
		xmlrpc_array_append_item(env,arr,val);
		//Release
		xmlrpc_DECREF(val);
	}

	//return
	return xmlok(env,arr);
}


xmlrpc_value* EndpointSetLocalCryptoSDES(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,5);
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int endpointId;
	int media;
	char *suite;
	char *key;
	xmlrpc_value *rtpMap;
	xmlrpc_parse_value(env, args.params, "(iiiss)", &sessionId,&endpointId,&media,&suite,&key);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->EndpointSetLocalCryptoSDES(endpointId,(MediaFrame::Type)media,suite,key,args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointSetRemoteCryptoSDES(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,5);
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int endpointId;
	int media;
	char *suite;
	char *key;
	xmlrpc_parse_value(env, args.params, "(iiiss)", &sessionId,&endpointId,&media,&suite,&key);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->EndpointSetRemoteCryptoSDES(endpointId,(MediaFrame::Type)media,suite,key,args.Role());

	
	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointSetRemoteCryptoDTLS(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,6);
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int endpointId;
	int media;
	char *setup;
	char *hash;
	char *fingerprint;
	xmlrpc_parse_value(env, args.params, "(iiisss)", &sessionId,&endpointId,&media,&setup,&hash,&fingerprint);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->EndpointSetRemoteCryptoDTLS(endpointId,(MediaFrame::Type)media,setup,hash,fingerprint,args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointGetLocalCryptoDTLSFingerprint(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::string fingerprint;
	char *hash;
	xmlrpc_parse_value(env, param_array, "(s)", &hash);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Check hash
	if (strcasecmp(hash,"sha-1")==0)
		//Gen fingerprint
		fingerprint = DTLSConnection::GetCertificateFingerPrint(DTLSConnection::SHA1);
	else if (strcasecmp(hash,"sha-256")==0)
		//Gen fingerprint
		fingerprint = DTLSConnection::GetCertificateFingerPrint(DTLSConnection::SHA256);
	else
		return 0;
	//Create array
	xmlrpc_value* arr = xmlrpc_build_value(env,"(s)",fingerprint.c_str());

	//return
	return xmlok(env,arr);
}
xmlrpc_value* EndpointSetLocalSTUNCredentials(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,5);
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int endpointId;
	int media;
	char *username;
	char *pwd;
	xmlrpc_parse_value(env, args.params, "(iiiss)", &sessionId,&endpointId,&media,&username,&pwd);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->EndpointSetLocalSTUNCredentials(endpointId,(MediaFrame::Type)media,username,pwd,args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointSetRemoteSTUNCredentials(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,5);
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int endpointId;
	int media;
	char *username;
	char *pwd;
	xmlrpc_value *rtpMap;
	xmlrpc_parse_value(env, args.params, "(iiiss)", &sessionId,&endpointId,&media,&username,&pwd);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->EndpointSetRemoteSTUNCredentials(endpointId,(MediaFrame::Type)media,username,pwd,args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}


xmlrpc_value* EndpointSetRTPProperties(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,4);
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int endpointId;
	int media;
	xmlrpc_value *map;
	xmlrpc_parse_value(env, args.params, "(iiiS)", &sessionId,&endpointId,&media,&map);

	//Aucun format n'a pris : les sorties du parse sont NON INITIALISEES, et les
	//lire est ce qui suit immediatement. Sans cette garde on suivait des
	//pointeurs sauvages, puis on construisait la reponse sur un env en faute —
	//ce qui ASSERE dans xmlrpc-c et abort() le processus (recette 2026-09-02).
	if (env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Get the rtp map
	Properties properties;

	//Get map size
	int j = xmlrpc_struct_size(env,map);

	//Parse rtp map
	for (int i=0;i<j;i++)
	{
		xmlrpc_value *key, *val;
		const char *strKey;
		const char *strVal;
		//Read member
		xmlrpc_struct_read_member(env,map,i,&key,&val);
		//Read name
		xmlrpc_parse_value(env,key,"s",&strKey);
		//Read value
		xmlrpc_parse_value(env,val,"s",&strVal);
		//Add to map
		properties[strKey] = strVal;
		//Decrement ref counter
		xmlrpc_DECREF(key);
		xmlrpc_DECREF(val);
	}

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->EndpointSetRTPProperties(endpointId,(MediaFrame::Type)media,properties,args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);

}

xmlrpc_value* EndpointStartSending(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,7);
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int endpointId;
	int media;
	int res = 0;
	char *sendIp;
	int sendPort;
	xmlrpc_value *rtpMap;
	//Profil d'adressage (NETWORK-CONFIGURATION.md) : DERNIER paramètre, facultatif. Absent
	//=> profil par défaut, soit exactement le comportement d'avant.
	const char *profile = NULL;
	xmlrpc_parse_value(env, args.params, "(iiisiSs)", &sessionId,&endpointId,&media,&sendIp,&sendPort,&rtpMap,&profile);

	if (env->fault_occurred)
	{
		// Try without the addressing profile (contrôleur antérieur)
		xmlrpc_env_clean(env);
		xmlrpc_env_init(env);
		profile = NULL;
		xmlrpc_parse_value(env, args.params, "(iiisiS)", &sessionId,&endpointId,&media,&sendIp,&sendPort,&rtpMap);
	}

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Get the rtp map
	RTPMap map;

	//Get map size
	int j = xmlrpc_struct_size(env,rtpMap);

	//Parse rtp map
	for (int i=0;i<j;i++)
	{
		xmlrpc_value *key, *val;
		const char *type;
		int codec;
		//Read member
		xmlrpc_struct_read_member(env,rtpMap,i,&key,&val);
		//Read name
		xmlrpc_parse_value(env,key,"s",&type);
		//Read value
		xmlrpc_parse_value(env,val,"i",&codec);
		//Add to map
		map[atoi(type)] = (VideoCodec::Type) codec;
		//Decrement ref counter
		xmlrpc_DECREF(key);
		xmlrpc_DECREF(val);
	}

	//Start sending video
	//Profil d'adressage d'abord : il décide de l'adresse liée, donc de
	//l'interface d'émission. Un profil inconnu, indisponible ou en désaccord
	//avec celui déjà fixé sur cette jambe est un ÉCHEC — retomber en silence sur
	//le défaut émettrait par la mauvaise interface, sans que rien ne le dise.
	{
		std::string error;
		if (!session->EndpointSetAddressProfile(endpointId,(MediaFrame::Type)media,profile,error,args.Role()))
			return xmlerror(env,(char*)error.c_str());
	}

	res = session->EndpointStartSending(endpointId,(MediaFrame::Type)media,sendIp,sendPort,map,args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointAddICECandidate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,4);
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos : {sessionId, endpointId, media, candidate}
	int sessionId;
	int endpointId;
	int media;
	char *candidate;
	xmlrpc_parse_value(env, args.params, "(iiis)", &sessionId,&endpointId,&media,&candidate);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Ajoute le candidat (trickle ICE Niveau 1)
	int res = session->EndpointAddICECandidate(endpointId,(MediaFrame::Type)media,candidate,args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointStartRTPTimeout(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,4);
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos : {sessionId, endpointId, media, timeoutMs} (gap 5)
	int sessionId;
	int endpointId;
	int media;
	int timeoutMs;
	xmlrpc_parse_value(env, args.params, "(iiii)", &sessionId,&endpointId,&media,&timeoutMs);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Arme/désarme le watchdog d'inactivité RTP (armé au SDP answer)
	int res = session->EndpointStartRTPTimeout(endpointId,(MediaFrame::Type)media,(DWORD)(timeoutMs>0?timeoutMs:0),args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointStopSending(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,3);
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int endpointId;
	int media;
	int res = 0;
	xmlrpc_parse_value(env, args.params, "(iii)", &sessionId,&endpointId,&media);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Stop sending video
	res = session->EndpointStopSending(endpointId,(MediaFrame::Type)media,args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"No se ha podido terminar la sessionerencia\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointStartReceiving(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,6);
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int endpointId;
	int media;
	int recPort = 0;
	xmlrpc_value *rtpMap;
	//P8a : `offer` (5e param, optionnel) porte les attributs codec de l'offre — même
	//contrat que le StartReceiving de l'API MCU : aujourd'hui son seul membre est
	//"fmtp", une struct PT -> paramètres. Struct plutôt que fmtp nu pour que le
	//négociateur puisse en demander plus sans un énième paramètre positionnel.
	xmlrpc_value *offer = NULL;
	//Profil d'adressage (NETWORK-CONFIGURATION.md) : DERNIER paramètre, facultatif.
	const char *profile = NULL;
	xmlrpc_parse_value(env, args.params, "(iiiSSs)", &sessionId,&endpointId,&media,&rtpMap,&offer,&profile);

	if (env->fault_occurred)
	{
		// Try without the addressing profile (contrôleur antérieur)
		xmlrpc_env_clean(env);
		xmlrpc_env_init(env);
		profile = NULL;
		xmlrpc_parse_value(env, args.params, "(iiiSS)", &sessionId,&endpointId,&media,&rtpMap,&offer);
	}

	if (env->fault_occurred)
	{
		// Try without the offer argument (pre-P8a controller)
		xmlrpc_env_clean(env);
		xmlrpc_env_init(env);
		offer = NULL;
		profile = NULL;
		xmlrpc_parse_value(env, args.params, "(iiiS)", &sessionId,&endpointId,&media,&rtpMap);
	}

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Get the rtp map
	RTPMap map;

	//Get map size
	int j = xmlrpc_struct_size(env,rtpMap);

	//Parse rtp map
	for (int i=0;i<j;i++)
	{
		xmlrpc_value *key, *val;
		const char *type;
		int codec;
		//Read member
		xmlrpc_struct_read_member(env,rtpMap,i,&key,&val);
		//Read name
		xmlrpc_parse_value(env,key,"s",&type);
		//Read value
		xmlrpc_parse_value(env,val,"i",&codec);
		//Add to map
		map[atoi(type)] = (VideoCodec::Type) codec;
		//Decrement ref counter
		xmlrpc_DECREF(key);
		xmlrpc_DECREF(val);
	}

	//P8a : le fmtp de l'offre, extrait du membre "fmtp" de `offer` (struct PT ->
	//paramètres, les paramètres SEULS sans "a=fmtp:<pt> "). Absent ou mal formé =>
	//map vide, et le serveur négocie alors contre sa seule configuration (le canal
	//codec.<x>.fmtp posé par EndpointSetRTPProperties, s'il a été alimenté).
	std::map<int,std::string> offerFmtp;
	if (offer)
	{
		xmlrpc_value* offerStruct = NULL;
		xmlrpc_struct_find_value(env,offer,"fmtp",&offerStruct);
		if (!env->fault_occurred && offerStruct)
		{
			int n = xmlrpc_struct_size(env,offerStruct);
			for (int i=0;i<n && !env->fault_occurred;i++)
			{
				xmlrpc_value *key, *val;
				const char *ptStr, *params;
				xmlrpc_struct_read_member(env,offerStruct,i,&key,&val);
				xmlrpc_parse_value(env,key,"s",&ptStr);
				xmlrpc_parse_value(env,val,"s",&params);
				if (!env->fault_occurred)
					offerFmtp[atoi(ptStr)] = params;
				xmlrpc_DECREF(key);
				xmlrpc_DECREF(val);
			}
			xmlrpc_DECREF(offerStruct);
		}
		//Un `offer` illisible ne coûte pas l'appel : on repart sur la config locale.
		if (env->fault_occurred)
		{
			xmlrpc_env_clean(env);
			xmlrpc_env_init(env);
			offerFmtp.clear();
			Log("EndpointStartReceiving: unreadable offer struct, negotiating against our own config\n");
		}
	}

	//Start receiving video and get listening port + fmtp négocié (phase 4).
	//P8a : le fmtp de l'offre descend jusqu'au négociateur, posé par PT.
	std::map<int,std::string> fmtpMap;
	//Profil d'adressage AVANT d'ouvrir la réception : c'est lui qui décide de
	//l'adresse liée, donc du port publié juste après — le relier ensuite
	//changerait un port que le contrôleur aurait déjà mis dans son SDP.
	{
		std::string error;
		if (!session->EndpointSetAddressProfile(endpointId,(MediaFrame::Type)media,profile,error,args.Role()))
			return xmlerror(env,(char*)error.c_str());
	}

	recPort = session->EndpointStartReceiving(endpointId,(MediaFrame::Type)media,map,fmtpMap,
	                                          offer ? &offerFmtp : NULL,args.Role());


	//Salimos (StartReceiving peut rendre -1 : protocole non supporté)
	if(recPort<=0)
		return xmlerror(env,"No se ha podido terminar la sessionerencia\n");

	Debug("Endpoint Rec Port=%d\n",recPort);

	//Retour enrichi (§5.2) : returnVal = [recPort, {"<pt>":"<params fmtp>"}].
	//Le second élément est ascendant-compatible : les clients existants ne lisent
	//que returnVal[0]. Un PT proposé non supporté a été filtré (décision D).
	//
	//NE PAS « corriger » en filtrant les valeurs vides. La struct est sérialisée
	//telle que le négociateur l'a remplie : TOUT PT accepté est une clé, y compris
	//les codecs SANS fmtp (valeur ""). La PRÉSENCE de la clé est le signal
	//d'acceptation — c'est la seule source dont le contrôleur SIP dispose pour
	//connaître l'ensemble accepté, donc filtrer les vides ferait disparaître PCMU,
	//PCMA, G722 et T140 de ses SDP. Contrat : JSR-309-API.md §6.7 (qui l'énonce
	//correctement) et nego_fmtp.md §5.2/§8-E, dont la formulation initiale disait
	//l'inverse et a été corrigée le 2026-08-05 pour se caler sur ce code.
	xmlrpc_value* fmtpStruct = xmlrpc_struct_new(env);
	for (std::map<int,std::string>::const_iterator it=fmtpMap.begin(); it!=fmtpMap.end(); ++it)
	{
		char ptStr[16];
		snprintf(ptStr,sizeof(ptStr),"%d",it->first);
		xmlrpc_value* v = xmlrpc_string_new(env,it->second.c_str());
		xmlrpc_struct_set_value(env,fmtpStruct,ptStr,v);
		xmlrpc_DECREF(v);
	}

	//Devolvemos el resultado
	xmlrpc_value* ret = xmlrpc_build_value(env,"(iS)",recPort,fmtpStruct);
	xmlrpc_DECREF(fmtpStruct);
	return xmlok(env,ret);
}

xmlrpc_value* EndpointStopReceiving(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,3);
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int endpointId;
	int media;
	int res = 0;
	xmlrpc_parse_value(env, args.params, "(iii)", &sessionId,&endpointId,&media);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Stop sending video
	res = session->EndpointStopReceiving(endpointId,(MediaFrame::Type)media,args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointRequestUpdate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,3);
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int endpointId;
	int media;
	int res = 0;
	xmlrpc_parse_value(env, args.params, "(iii)", &sessionId,&endpointId,&media);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Stop sending text
	res = session->EndpointRequestUpdate(endpointId,(MediaFrame::Type)media,args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointAttachToPlayer(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int endpointId;
	int playerId;
	int media;
	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId,&endpointId,&playerId,&media);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->EndpointAttachToPlayer(endpointId,playerId,(MediaFrame::Type)media);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointAttachToEndpoint(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,4);
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int endpointId;
	int sourceId;
	int media;
	xmlrpc_parse_value(env, args.params, "(iiii)", &sessionId,&endpointId,&sourceId,&media);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->EndpointAttachToEndpoint(endpointId,sourceId,(MediaFrame::Type)media,args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointAttachToAudioMixerPort(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int endpointId;
	int mixerId;
	int portId;
	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId,&endpointId,&mixerId,&portId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->EndpointAttachToAudioMixerPort(endpointId,mixerId,portId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointAttachToVideoMixerPort(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,4);
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int endpointId;
	int mixerId;
	int portId;
	xmlrpc_parse_value(env, args.params, "(iiii)", &sessionId,&endpointId,&mixerId,&portId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->EndpointAttachToVideoMixerPort(endpointId,mixerId,portId,args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}
xmlrpc_value* EndpointAttachToAudioTranscoder(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int endpointId;
	int transcoderId;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId,&endpointId,&transcoderId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

        std::shared_ptr<Endpoint> ep = session->GetEndpoint(endpointId);
        if (ep == NULL)
        {
            return xmlerror(env,"The endpoint does not exist");
        }
        
        std::shared_ptr<AudioTranscoder> tr = session->GetAudioTranscoder(transcoderId);
        if (tr == NULL)
        {
            return xmlerror(env,"The audio transcoder does not exist");
        }
        
        //Log endpoint tag name
	Log("-[endpoint:%ls] ==> [audio transcoder:%ls]\n",
            ep->GetName().c_str(),tr->GetName().c_str());

        //AudioTranscoder EST un Joinable (source) : on passe le shared_ptr, dont
        //l'endpoint dérivera un weak_ptr `joined` (C-13, lien A).
        int res = ep->Attach(MediaFrame::Audio,MediaFrame::VIDEO_MAIN,tr);
	//La borramosmedia Session


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointAttachToVideoTranscoder(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int endpointId;
	int videoTranscoderId;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId,&endpointId,&videoTranscoderId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->EndpointAttachToVideoTranscoder(endpointId,videoTranscoderId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* EndpointDettach(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,3);
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int endpointId;
	int media;
	xmlrpc_parse_value(env, args.params, "(iii)", &sessionId,&endpointId,&media);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->EndpointDettach(endpointId,(MediaFrame::Type)media,args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* AudioMixerCreate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	char *str;
	xmlrpc_parse_value(env, param_array, "(is)", &sessionId, &str);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Parse string
	parser.Parse((BYTE*)str,strlen(str));

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Create player
	int mixerId = session->AudioMixerCreate(parser.GetWString());


	//Salimos
	if(mixerId<0)
		return xmlerror(env,"Could not create media mixer\n");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",mixerId));
}

xmlrpc_value* AudioMixerDelete(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int mixerId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId, &mixerId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->AudioMixerDelete(mixerId);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not delete player\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* AudioMixerPortCreate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int mixerId;
	char *str;
	xmlrpc_parse_value(env, param_array, "(iis)", &sessionId, &mixerId, &str);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Parse string
	parser.Parse((BYTE*)str,strlen(str));

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Create player
	int portId = session->AudioMixerPortCreate(mixerId,parser.GetWString());


	//Salimos
	if(portId<0)
		return xmlerror(env,"Could not set input token for media bridge\n");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",portId));
}


xmlrpc_value* AudioMixerPortSetCodec(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int mixerId;
	int portId;
	int codec;
	Properties properties;
	xmlrpc_value *map;
	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId, &mixerId, &portId, &codec);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->AudioMixerPortSetCodec(mixerId,portId,(AudioCodec::Type)codec);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not delete player\n");

	//Devolvemos el resultado
	return xmlok(env);
}


xmlrpc_value* AudioMixerPortDelete(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int mixerId;
	int portId;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId, &mixerId, &portId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->AudioMixerPortDelete(mixerId,portId);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not delete mixer port\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* AudioMixerPortAttachToPlayer(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int mixerId;
	int portId;
	int playerId;

	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId,&mixerId,&portId,&playerId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->AudioMixerPortAttachToPlayer(mixerId,portId,playerId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* AudioMixerPortAttachToEndpoint(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int mixerId;
	int portId;
	int endpointId;
	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId,&mixerId,&portId,&endpointId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->AudioMixerPortAttachToEndpoint(mixerId,portId,endpointId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* AudioMixerPortDettach(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int mixerId;
	int portId;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId,&mixerId,&portId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->AudioMixerPortDettach(mixerId,portId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoMixerCreate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	char *str;
	xmlrpc_parse_value(env, param_array, "(is)", &sessionId, &str);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Parse string
	parser.Parse((BYTE*)str,strlen(str));

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Create player
	int mixerId = session->VideoMixerCreate(parser.GetWString());


	//Salimos
	if(mixerId<0)
		return xmlerror(env,"Could not create media mixer\n");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",mixerId));
}

xmlrpc_value* VideoMixerDelete(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int mixerId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId, &mixerId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->VideoMixerDelete(mixerId);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not delete player\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoMixerPortCreate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int mixerId;
	char *str;
	int mosaicId;
	xmlrpc_parse_value(env, param_array, "(iisi)", &sessionId, &mixerId, &str, &mosaicId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Parse string
	parser.Parse((BYTE*)str,strlen(str));

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Create player
	int portId = session->VideoMixerPortCreate(mixerId,parser.GetWString(),mosaicId);


	//Salimos
	if(portId<0)
		return xmlerror(env,"Could not set input token for media bridge\n");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",portId));
}

xmlrpc_value* VideoMixerPortDelete(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int mixerId;
	int portId;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId, &mixerId, &portId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->VideoMixerPortDelete(mixerId,portId);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not delete mixer port\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoMixerPortSetCodec(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int mixerId;
	int portId;
	int codec;
	int size;
	int fps;
	int bitrate;
	int intraPeriod;
	xmlrpc_parse_value(env, param_array, "(iiiiiiii)", &sessionId, &mixerId, &portId, &codec, &size, &fps, &bitrate, &intraPeriod);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Create player
	int res = session->VideoMixerPortSetCodec(mixerId,portId,(VideoCodec::Type)codec,size,fps,bitrate,intraPeriod);
	

	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoMixerPortAttachToPlayer(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int mixerId;
	int portId;
	int playerId;

	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId,&mixerId,&portId,&playerId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->VideoMixerPortAttachToPlayer(mixerId,portId,playerId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoMixerPortAttachToEndpoint(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,4);
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int mixerId;
	int portId;
	int endpointId;
	xmlrpc_parse_value(env, args.params, "(iiii)", &sessionId,&mixerId,&portId,&endpointId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->VideoMixerPortAttachToEndpoint(mixerId,portId,endpointId,args.Role());


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoMixerPortDettach(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int mixerId;
	int portId;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId,&mixerId,&portId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->VideoMixerPortDettach(mixerId,portId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoMixerMosaicCreate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int mixerId;
	int comp;
	int size;
	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId, &mixerId, &comp, &size);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Create player
	int mosaicId = session->VideoMixerMosaicCreate(mixerId,(Mosaic::Type)comp,size);


	//Salimos
	if(mosaicId<0)
		return xmlerror(env,"Could not set input token for media bridge\n");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",mosaicId));
}

xmlrpc_value* VideoMixerMosaicDelete(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int mixerId;
	int mosaicId;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId, &mixerId, &mosaicId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->VideoMixerMosaicDelete(mixerId,mosaicId);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not delete mixer port\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoMixerMosaicSetSlot(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int mixerId;
	int portId;
	int mosaicId;
	int num;

	xmlrpc_parse_value(env, param_array, "(iiiii)", &sessionId,&mixerId,&mosaicId,&num,&portId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->VideoMixerMosaicSetSlot(mixerId,mosaicId,num,portId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoMixerMosaicSetCompositionType(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int mixerId;
	int mosaicId;
	int comp;
	int size;
	xmlrpc_parse_value(env, param_array, "(iiiii)", &sessionId,&mixerId,&mosaicId,&comp,&size);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->VideoMixerMosaicSetCompositionType(mixerId,mosaicId,(Mosaic::Type)comp,size);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoMixerMosaicSetOverlayPNG(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int mixerId;
	int mosaicId;
	char* overlay;
	xmlrpc_parse_value(env, param_array, "(iiis)", &sessionId,&mixerId,&mosaicId,&overlay);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->VideoMixerMosaicSetOverlayPNG(mixerId,mosaicId,overlay);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoMixerMosaicResetOverlay(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int mixerId;
	int mosaicId;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId,&mixerId,&mosaicId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->VideoMixerMosaicResetSetOverlay(mixerId,mosaicId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoMixerMosaicAddPort(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int mixerId;
	int mosaicId;
	int portId;
	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId,&mixerId,&mosaicId,&portId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->VideoMixerMosaicAddPort(mixerId,mosaicId,portId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoMixerMosaicRemovePort(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int mixerId;
	int mosaicId;
	int portId;
	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId,&mixerId,&mosaicId,&portId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->VideoMixerMosaicRemovePort(mixerId,mosaicId,portId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* AudioTranscoderCreate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	char *str;
	xmlrpc_parse_value(env, param_array, "(is)", &sessionId, &str);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Parse string
	parser.Parse((BYTE*)str,strlen(str));

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Create player
	int trId = session->AudioTranscoderCreate(parser.GetWString());


	//Salimos
	if(trId<0)
		return xmlerror(env,"Could not create audio transcoder\n");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",trId));
}

xmlrpc_value* AudioTranscoderDelete(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int trId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId, &trId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->AudioTranscoderDelete(trId);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not delete audio transcoder\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* AudioTranscoderSetCodec(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int transcoderId;
	int codec;
	Properties props;
	xmlrpc_value *map;

	xmlrpc_parse_value(env, param_array, "(iiiS)", &sessionId, &transcoderId, &codec, &map);
	
	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	xmlparsemap(env, map, props);

        std::shared_ptr<AudioTranscoder> tr = session->GetAudioTranscoder(transcoderId);
        if (tr == NULL)
        {
            return xmlerror(env,"The audio transcoder does not exist");
        }
        
        
	//Create player
	int res = tr->SetCodec(codec);

	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* AudioTranscoderAttachToEndpoint(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int transcoderId;
	int endpointId;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId,&transcoderId,&endpointId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

        std::shared_ptr<Endpoint> ep = session->GetEndpoint(endpointId);
        if (ep == NULL)
        {
            return xmlerror(env, "Endpoint does not exist");
        }
        
        std::shared_ptr<AudioTranscoder> tr = session->GetAudioTranscoder(transcoderId);
        if (tr == NULL)
        {
            return xmlerror(env, "Audio Transcoder does not exist");
        }
            
	//La borramos
       Log("-[audio transcoder:%ls] ==> [endpoint:%ls]\n",
            tr->GetName().c_str(), ep->GetName().c_str());

	int res = tr->Attach(ep->GetJoinable(MediaFrame::Audio));


	//Salimos
	if(!res)
		return xmlerror(env,"Error: failed to attach Audio Transcoder to Endpoint\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* AudioTranscoderDettach(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int transcoderId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId, &transcoderId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

        std::shared_ptr<AudioTranscoder> tr = session->GetAudioTranscoder(transcoderId);
        if (tr == NULL)
        {
            return xmlerror(env, "Audio Transcoder does not exist");
        }
            
	//La borramos
	int res = tr->Dettach();


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}


xmlrpc_value* VideoTranscoderCreate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	char *str;
	xmlrpc_parse_value(env, param_array, "(is)", &sessionId, &str);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Parse string
	parser.Parse((BYTE*)str,strlen(str));

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Create player
	int mixerId = session->VideoTranscoderCreate(parser.GetWString());


	//Salimos
	if(mixerId<0)
		return xmlerror(env,"Could not create video transcoder\n");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",mixerId));
}

xmlrpc_value* VideoTranscoderDelete(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int videoTranscoderId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId, &videoTranscoderId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"Media session not found\n");

	//La borramos
	bool res = session->VideoTranscoderDelete(videoTranscoderId);


	//Salimos
	if(!res)
		return xmlerror(env,"Could not delete video transcoder\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoTranscoderFPU(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int videoTranscoderId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId, &videoTranscoderId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//Create player
	int res = session->VideoTranscoderFPU(videoTranscoderId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoTranscoderSetCodec(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	//Parseamos
	int sessionId;
	int videoTranscoderId;
	int codec;
	int size;
	int fps;
	int bitrate;
	int intraPeriod;
	Properties props;
	xmlrpc_value *map;

	xmlrpc_parse_value(env, param_array, "(iiiiiiiS)", &sessionId, &videoTranscoderId, &codec, &size, &fps, &bitrate, &intraPeriod, &map);


	
	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	xmlparsemap(env, map, props);

	//Create player
	int res = session->VideoTranscoderSetCodec(videoTranscoderId,(VideoCodec::Type)codec,size,fps,bitrate,intraPeriod, props);

	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoTranscoderAttachToEndpoint(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int videoTranscoderId;
	int endpointId;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId,&videoTranscoderId,&endpointId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->VideoTranscoderAttachToEndpoint(videoTranscoderId,endpointId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* VideoTranscoderDettach(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int sessionId;
	int videoTranscoderId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId,&videoTranscoderId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->VideoTranscoderDettach(videoTranscoderId);


	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* GetMediaCandidates(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	//Rôle facultatif, en dernier après la signature complète.
	TrailingRole args(env,param_array,4);
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int protocol;
	int media;
	int sessionId;
	int endPointId;
	char* url =  NULL ;
	
	xmlrpc_parse_value(env, args.params, "(iiii)", &sessionId,&endPointId,&protocol,&media);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;
	
	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	std::shared_ptr<Endpoint> endpoint = session->GetEndpoint(endPointId);
	
	if (endpoint != NULL)
	{
		url = endpoint->GetMediaCandidates((MediaFrame::MediaProtocol ) protocol,( MediaFrame::Type ) media,args.Role());
		
		if (url != NULL)
		{
			xmlrpc_value* arr = xmlrpc_build_value(env,"(s)",url);
			free(url);
			//Devolvemos el resultado
			return xmlok(env,arr);
		}
		else
		{
			return xmlerror(env,"Could not retrieve media candidates.");
		}
	}
	else
	{
		return xmlerror(env,"Could not retrieve endpoint.");
	}	
}

/**
 * SetupDataChannel(sessionId, endpointId, media, remoteSctpPort)
 *   -> [localSctpPort, maxMessageSize, streamId]
 *
 * Les paramètres SCTP d'une jambe texte-sur-data-channel. Le contrôleur nous
 * donne le `a=sctp-port` du pair et repart avec les nôtres, qu'il publie dans
 * son SDP : ce que le serveur sait de lui-même, c'est à lui qu'on le demande.
 * `streamId` vaut -1 tant que le canal n'est pas ouvert — il ne sert qu'à un
 * `a=dcmap`. À appeler APRÈS ConfigureMediaConnection avec proto = SCTP.
 */
xmlrpc_value* SetupDataChannel(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	int sessionId;
	int endPointId;
	int media;
	int remoteSCTPPort;

	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId,&endPointId,&media,&remoteSCTPPort);

	if(env->fault_occurred)
		return 0;

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	std::shared_ptr<Endpoint> endpoint = session->GetEndpoint(endPointId);

	if (endpoint == NULL)
		return xmlerror(env,"Could not retrieve endpoint.");

	WORD  localSCTPPort  = 0;
	DWORD maxMessageSize = 0;
	int   streamId       = -1;

	if (!endpoint->SetupDataChannel((MediaFrame::Type) media,(WORD) remoteSCTPPort,
					localSCTPPort,maxMessageSize,streamId))
		return xmlerror(env,"Could not setup data channel.");

	xmlrpc_value* arr = xmlrpc_build_value(env,"(iii)",
					       (int) localSCTPPort,(int) maxMessageSize,streamId);

	return xmlok(env,arr);
}

xmlrpc_value* ConfigureMediaConnection(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	 //Parseamos
	int		sessionId;
	int 	media;
	int 	role;
	int 	proto;
	int 	endPointId;
	char*	token;
	char* 	expectedPayload;
	
	//( MediaFrame::Type media, 
	//	MediaFrame::MediaRole role, 
	//	MediaFrame::MediaProtocol proto, 
	//	const char * expectedPayload )
	
	xmlrpc_parse_value(env, param_array, "(iiiiiss)", &sessionId, &endPointId, &media, &role , &proto, &token, &expectedPayload);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;
		
	//Obtenemos la referencia
	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	//La borramos
	int res = session->ConfigureMediaConnection(endPointId,(MediaFrame::Type) media,(MediaFrame::MediaRole) role , (MediaFrame::MediaProtocol) proto, token , expectedPayload);

	
	//Salimos
	if(!res)
		return xmlerror(env,"Error\n");

	//Devolvemos el resultado
	return xmlok(env);
}

/**
 * ConnectMediaConnection — la jambe texte SORTANTE, celle où le mediaserver
 * joue le navigateur (docs/conception/WS-CLIENT/SPEC.md §4.8).
 *
 * Elle bascule le port en WS puis ouvre la connexion vers `url`. Aucun token
 * n'est enregistré : personne n'entrera par NOTRE serveur pour cette jambe.
 * C'est pourquoi elle ne réutilise pas ConfigureMediaConnection, qui exige un
 * token non vide pour WS.
 *
 * Le succès est ASYNCHRONE : il dit que la jambe est armée, pas qu'elle est
 * ouverte. Seule une URL inutilisable — schéma inconnu, hôte absent — est une
 * faute immédiate. L'ouverture et chaque perte se disent par la file
 * d'événements (EndpointConnectedEvent, EndpointDisconnectedEvent).
 */
xmlrpc_value* ConnectMediaConnection(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	JSR309Manager *jsr = (JSR309Manager*)user_data;
	std::shared_ptr<MediaSession> session;

	int	sessionId;
	int	endPointId;
	int	media;
	int	role;
	char*	url;

	xmlrpc_parse_value(env, param_array, "(iiiis)", &sessionId, &endPointId, &media, &role, &url);

	if(env->fault_occurred)
		return 0;

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	std::shared_ptr<Endpoint> endpoint = session->GetEndpoint(endPointId);

	if (endpoint == NULL)
		return xmlerror(env,"Could not retrieve endpoint.");

	if (endpoint->ConnectMediaConnection((MediaFrame::Type) media,(MediaFrame::MediaRole) role, url) != 1)
		return xmlerror(env,"Could not arm the outgoing media connection.");

	return xmlok(env);
}


/**
 * GetNetworkProfiles — mêmes profils, même contrat que l'API MCU.
 *
 * Le contrôleur doit pouvoir DEMANDER ce que le serveur sait de lui-même : une
 * capacité qui existe dans le code mais qu'aucune API ne permet d'interroger
 * force le contrôleur à la déclarer de son côté, et cette copie dérive.
 *
 * Retour : les QUATRE profils, disponibles ou non.
 */
static xmlrpc_value* GetNetworkProfiles(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	xmlrpc_value* arr = xmlrpc_array_new(env);

	for (int i=0;i<AddressProfiles::Count;++i)
	{
		const AddressProfiles::Id id = (AddressProfiles::Id)i;

		const bool        available = AddressProfiles::IsAvailable(id);
		const IPAddress   bind      = AddressProfiles::BindAddress(id);
		const IPAddress   announced = AddressProfiles::AnnouncedAddress(id);
		const std::string bindStr   = bind.IsSet() ? bind.ToString() : std::string();
		const std::string annStr    = announced.IsSet() ? announced.ToString() : std::string();

		const char*       source    = available ? AddressProfiles::NameOf(AddressProfiles::SourceOf(id)) : "";
		const std::string iface     = AddressProfiles::InterfaceOf(id);

		xmlrpc_value* profile = xmlrpc_build_value(env,"{s:s,s:b,s:s,s:s,s:b,s:s,s:s}",
			"name",      AddressProfiles::NameOf(id),
			"available", (xmlrpc_bool)available,
			"announced", annStr.c_str(),
			"bind",      bindStr.c_str(),
			"default",   (xmlrpc_bool)(id==AddressProfiles::Default()),
			"source",    source,
			"interface", iface.c_str());

		xmlrpc_array_append_item(env,arr,profile);
		xmlrpc_DECREF(profile);
	}

	return xmlok(env,arr);
}

/**************************************
* SpeechProcessor (SPEC SPEECH-PROCESSOR §8.1, contrat docs/JSR-309-API.md §6.13)
**************************************/
//Refus explicites, pour que le contrôleur sache QUOI corriger : un port vaut
//0 (A) ou 1 (B), et la vidéo va d'endpoint à endpoint (EndpointAttachToEndpoint).
static xmlrpc_value* SpeechProcessorCheck(xmlrpc_env *env,int port,int media)
{
	if (!SpeechProcessor::IsValidPort(port))
		return xmlerror(env,"SpeechProcessor port must be 0 (A) or 1 (B)");
	if (media!=-1 && !SpeechProcessor::IsSupportedMedia((MediaFrame::Type)media))
		return xmlerror(env,"SpeechProcessor carries audio and text only: attach video endpoint to endpoint");
	return NULL;
}

xmlrpc_value* SpeechProcessorCreate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	int sessionId;
	char *str;
	xmlrpc_parse_value(env, param_array, "(is)", &sessionId, &str);
	if(env->fault_occurred)
		return 0;

	parser.Parse((BYTE*)str,strlen(str));

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	int spId = session->SpeechProcessorCreate(parser.GetWString());
	if(spId<0)
		return xmlerror(env,"Could not create speech processor\n");

	return xmlok(env,xmlrpc_build_value(env,"(i)",spId));
}

xmlrpc_value* SpeechProcessorDelete(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	int sessionId;
	int spId;
	xmlrpc_parse_value(env, param_array, "(ii)", &sessionId, &spId);
	if(env->fault_occurred)
		return 0;

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	if(!session->SpeechProcessorDelete(spId))
		return xmlerror(env,"Speech processor not found\n");

	return xmlok(env);
}

xmlrpc_value* SpeechProcessorPortSetCodec(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	int sessionId;
	int spId;
	int port;
	int codec;
	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId, &spId, &port, &codec);
	if(env->fault_occurred)
		return 0;

	if (xmlrpc_value* refused = SpeechProcessorCheck(env,port,-1))
		return refused;

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	if(!session->SpeechProcessorPortSetCodec(spId,port,(AudioCodec::Type)codec))
		return xmlerror(env,"Could not set speech processor port codec\n");

	return xmlok(env);
}

xmlrpc_value* SpeechProcessorSetComfortNoise(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	int sessionId;
	int spId;
	int port;
	int dbov;
	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId, &spId, &port, &dbov);
	if(env->fault_occurred)
		return 0;

	if (xmlrpc_value* refused = SpeechProcessorCheck(env,port,-1))
		return refused;
	if (dbov>0 || dbov<SpeechProcessor::MinComfortNoiseDbov)
		return xmlerror(env,"Comfort noise level must be between -96 and 0 dBov (0 = silence)");

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	if(!session->SpeechProcessorSetComfortNoise(spId,port,dbov))
		return xmlerror(env,"Could not set comfort noise\n");

	return xmlok(env);
}

xmlrpc_value* SpeechProcessorAttachToEndpoint(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	int sessionId;
	int spId;
	int port;
	int endpointId;
	int media;
	xmlrpc_parse_value(env, param_array, "(iiiii)", &sessionId, &spId, &port, &endpointId, &media);
	if(env->fault_occurred)
		return 0;

	if (xmlrpc_value* refused = SpeechProcessorCheck(env,port,media))
		return refused;

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	if(!session->SpeechProcessorAttachToEndpoint(spId,port,endpointId,(MediaFrame::Type)media))
		return xmlerror(env,"Could not attach speech processor to endpoint\n");

	return xmlok(env);
}

xmlrpc_value* EndpointAttachToSpeechProcessor(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	int sessionId;
	int endpointId;
	int spId;
	int port;
	int media;
	xmlrpc_parse_value(env, param_array, "(iiiii)", &sessionId, &endpointId, &spId, &port, &media);
	if(env->fault_occurred)
		return 0;

	if (xmlrpc_value* refused = SpeechProcessorCheck(env,port,media))
		return refused;

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	if(!session->EndpointAttachToSpeechProcessor(endpointId,spId,port,(MediaFrame::Type)media))
		return xmlerror(env,"Could not attach endpoint to speech processor\n");

	return xmlok(env);
}

xmlrpc_value* SpeechProcessorDettach(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	int sessionId;
	int spId;
	int port;
	int media;
	xmlrpc_parse_value(env, param_array, "(iiii)", &sessionId, &spId, &port, &media);
	if(env->fault_occurred)
		return 0;

	if (xmlrpc_value* refused = SpeechProcessorCheck(env,port,media))
		return refused;

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	if(!session->SpeechProcessorDettach(spId,port,(MediaFrame::Type)media))
		return xmlerror(env,"Could not dettach speech processor\n");

	return xmlok(env);
}

xmlrpc_value* SpeechProcessorStartRecognition(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	int sessionId;
	int spId;
	int port;
	xmlrpc_bool toEvents;
	int textPort;
	xmlrpc_bool halfDuplex;
	xmlrpc_parse_value(env, param_array, "(iiibib)", &sessionId, &spId, &port, &toEvents, &textPort, &halfDuplex);
	if(env->fault_occurred)
		return 0;

	if (xmlrpc_value* refused = SpeechProcessorCheck(env,port,-1))
		return refused;
	if (textPort!=-1 && !SpeechProcessor::IsValidPort(textPort))
		return xmlerror(env,"SpeechProcessor textPort must be 0 (A), 1 (B) or -1 (none)");
	if (!toEvents && textPort==-1)
		return xmlerror(env,"Recognized text must go somewhere: toEvents, textPort or both");

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");
	if(!session->HasSpeechService())
		return xmlerror(env,"speech service not configured");

	if(!session->SpeechProcessorStartRecognition(spId,port,toEvents,textPort,halfDuplex))
		return xmlerror(env,"Could not start recognition\n");

	return xmlok(env);
}

xmlrpc_value* SpeechProcessorStopRecognition(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	int sessionId;
	int spId;
	int port;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId, &spId, &port);
	if(env->fault_occurred)
		return 0;

	if (xmlrpc_value* refused = SpeechProcessorCheck(env,port,-1))
		return refused;

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	if(!session->SpeechProcessorStopRecognition(spId,port))
		return xmlerror(env,"Could not stop recognition\n");

	return xmlok(env);
}

xmlrpc_value* SpeechProcessorStartSynthesis(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	int sessionId;
	int spId;
	int port;
	int textSourcePort;
	char *voice;
	xmlrpc_bool announceCorrections;
	xmlrpc_parse_value(env, param_array, "(iiiisb)", &sessionId, &spId, &port, &textSourcePort, &voice, &announceCorrections);
	if(env->fault_occurred)
		return 0;

	if (xmlrpc_value* refused = SpeechProcessorCheck(env,port,-1))
		return refused;
	if (textSourcePort!=-1 && !SpeechProcessor::IsValidPort(textSourcePort))
		return xmlerror(env,"SpeechProcessor textSourcePort must be 0 (A), 1 (B) or -1 (controller only)");

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");
	if(!session->HasSpeechService())
		return xmlerror(env,"speech service not configured");

	if(!session->SpeechProcessorStartSynthesis(spId,port,textSourcePort,voice,announceCorrections))
		return xmlerror(env,"Could not start synthesis\n");

	return xmlok(env);
}

xmlrpc_value* SpeechProcessorStopSynthesis(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	int sessionId;
	int spId;
	int port;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId, &spId, &port);
	if(env->fault_occurred)
		return 0;

	if (xmlrpc_value* refused = SpeechProcessorCheck(env,port,-1))
		return refused;

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");

	if(!session->SpeechProcessorStopSynthesis(spId,port))
		return xmlerror(env,"Could not stop synthesis\n");

	return xmlok(env);
}

xmlrpc_value* SpeechProcessorSay(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	int sessionId;
	int spId;
	int port;
	char *text;
	xmlrpc_parse_value(env, param_array, "(iiis)", &sessionId, &spId, &port, &text);
	if(env->fault_occurred)
		return 0;

	if (xmlrpc_value* refused = SpeechProcessorCheck(env,port,-1))
		return refused;

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");
	if(!session->SpeechProcessorIsSynthesisActive(spId,port))
		return xmlerror(env,"speech synthesis not active on this port");

	int sayId = session->SpeechProcessorSay(spId,port,text);
	if(sayId<=0)
		return xmlerror(env,"Nothing to say");

	return xmlok(env,xmlrpc_build_value(env,"(i)",sayId));
}

xmlrpc_value* SpeechProcessorStopSpeaking(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	std::shared_ptr<MediaSession> session;
	JSR309Manager *jsr = (JSR309Manager*)user_data;

	int sessionId;
	int spId;
	int port;
	xmlrpc_parse_value(env, param_array, "(iii)", &sessionId, &spId, &port);
	if(env->fault_occurred)
		return 0;

	if (xmlrpc_value* refused = SpeechProcessorCheck(env,port,-1))
		return refused;

	if(!jsr->GetMediaSessionRef(sessionId,session))
		return xmlerror(env,"The media Session does not exist");
	if(!session->SpeechProcessorIsSynthesisActive(spId,port))
		return xmlerror(env,"speech synthesis not active on this port");

	if(!session->SpeechProcessorStopSpeaking(spId,port))
		return xmlerror(env,"Could not stop speaking\n");

	return xmlok(env);
}

XmlHandlerCmd jsr309CmdList[] =
{
	{"GetNetworkProfiles",			GetNetworkProfiles},
	{"EndpointGetLocalCryptoDTLSFingerprint",EndpointGetLocalCryptoDTLSFingerprint},
	{"EventQueueCreate",			EventQueueCreate},
	{"EventQueueDelete",			EventQueueDelete},
	{"MediaSessionCreate",			MediaSessionCreate},
	{"MediaSessionDelete",			MediaSessionDelete},
	{"PlayerCreate",			PlayerCreate},
	{"PlayerOpen",				PlayerOpen},
	{"PlayerPlay",				PlayerPlay},
	{"PlayerSeek",				PlayerSeek},
	{"PlayerStop",				PlayerStop},
	{"PlayerClose",				PlayerClose},
	{"PlayerDelete",			PlayerDelete},
	{"RecorderCreate",			RecorderCreate},
	{"RecorderRecord",			RecorderRecord},
	{"RecorderStop",			RecorderStop},
	{"RecorderDelete",			RecorderDelete},
	{"RecorderAttachToEndpoint",		RecorderAttachToEndpoint},
	{"RecorderAttachToAudioMixerPort",	RecorderAttachToAudioMixerPort},
	{"RecorderAttachToVideoMixerPort",	RecorderAttachToVideoMixerPort},
	{"RecorderDettach",			RecorderDettach},
	{"EndpointCreate",			EndpointCreate},
	{"EndpointCreateVideoStream",		EndpointCreateVideoStream},
	{"EndpointDeleteVideoStream",		EndpointDeleteVideoStream},
	{"EndpointDelete",			EndpointDelete},
	{"EndpointSetRemoteCryptoSDES",		EndpointSetRemoteCryptoSDES},
	{"EndpointSetLocalCryptoSDES",		EndpointSetLocalCryptoSDES},
	{"EndpointSetLocalSTUNCredentials",	EndpointSetLocalSTUNCredentials},
	{"EndpointSetRemoteSTUNCredentials",	EndpointSetRemoteSTUNCredentials},
	{"EndpointSetRemoteCryptoDTLS",		EndpointSetRemoteCryptoDTLS},
	{"EndpointSetRTPProperties",		EndpointSetRTPProperties},
	{"EndpointStartSending",		EndpointStartSending},
	{"EndpointAddICECandidate",		EndpointAddICECandidate},
	{"EndpointStartRTPTimeout",		EndpointStartRTPTimeout},
	{"EndpointStopSending",			EndpointStopSending},
	{"EndpointStartReceiving",		EndpointStartReceiving},
	{"EndpointStopReceiving",		EndpointStopReceiving},
	{"EndpointRequestUpdate",		EndpointRequestUpdate},
	{"EndpointAttachToPlayer",		EndpointAttachToPlayer},
	{"EndpointAttachToEndpoint",		EndpointAttachToEndpoint},
	{"EndpointAttachToAudioMixerPort",	EndpointAttachToAudioMixerPort},
	{"EndpointAttachToVideoMixerPort",	EndpointAttachToVideoMixerPort},
	{"EndpointAttachToAudioTranscoder",	EndpointAttachToAudioTranscoder},        
	{"EndpointAttachToVideoTranscoder",	EndpointAttachToVideoTranscoder},        
	{"EndpointDettach",			EndpointDettach},
	{"EndpointGetStatistics",	EndpointGetStatistics},
	{"AudioMixerCreate",			AudioMixerCreate},
	{"AudioMixerDelete",			AudioMixerDelete},
	{"AudioMixerPortCreate",		AudioMixerPortCreate},
	{"AudioMixerPortSetCodec",		AudioMixerPortSetCodec},
	{"AudioMixerPortDelete",		AudioMixerPortDelete},
	{"AudioMixerPortAttachToEndpoint",	AudioMixerPortAttachToEndpoint},
	{"AudioMixerPortAttachToPlayer",	AudioMixerPortAttachToPlayer},
	{"AudioMixerPortDettach",		AudioMixerPortDettach},
	{"VideoMixerCreate",			VideoMixerCreate},
	{"VideoMixerDelete",			VideoMixerDelete},
	{"VideoMixerPortCreate",		VideoMixerPortCreate},
	{"VideoMixerPortDelete",		VideoMixerPortDelete},
	{"VideoMixerPortSetCodec",		VideoMixerPortSetCodec},
	{"VideoMixerPortAttachToEndpoint",	VideoMixerPortAttachToEndpoint},
	{"VideoMixerPortAttachToPlayer",	VideoMixerPortAttachToPlayer},
	{"VideoMixerPortDettach",		VideoMixerPortDettach},
	{"VideoMixerMosaicCreate",		VideoMixerMosaicCreate},
	{"VideoMixerMosaicDelete",		VideoMixerMosaicDelete},
	{"VideoMixerMosaicSetSlot",		VideoMixerMosaicSetSlot},
	{"VideoMixerMosaicSetCompositionType",	VideoMixerMosaicSetCompositionType},
	{"VideoMixerMosaicSetOverlayPNG",	VideoMixerMosaicSetOverlayPNG},
	{"VideoMixerMosaicResetOverlay",	VideoMixerMosaicResetOverlay},
	{"VideoMixerMosaicAddPort",		VideoMixerMosaicAddPort},
	{"VideoMixerMosaicRemovePort",		VideoMixerMosaicRemovePort},
	{"AudioTranscoderCreate",		AudioTranscoderCreate},
	{"AudioTranscoderDelete",		AudioTranscoderDelete},
        {"AudioTranscoderSetCodec",             AudioTranscoderSetCodec},
        {"AudioTranscoderAttachToEndpoint",     AudioTranscoderAttachToEndpoint},
	{"AudioTranscoderDettach",		AudioTranscoderDettach},
	{"VideoTranscoderCreate",		VideoTranscoderCreate},
	{"VideoTranscoderDelete",		VideoTranscoderDelete},
	{"VideoTranscoderSetCodec",		VideoTranscoderSetCodec},
	{"VideoTranscoderFPU",			VideoTranscoderFPU},
	{"VideoTranscoderAttachToEndpoint",	VideoTranscoderAttachToEndpoint},
	{"VideoTranscoderDettach",		VideoTranscoderDettach},
	{"GetMediaCandidates",			GetMediaCandidates},	
	{"ConfigureMediaConnection",	ConfigureMediaConnection},
	{"ConnectMediaConnection",	ConnectMediaConnection},
	{"SetupDataChannel",		SetupDataChannel},
	{"SpeechProcessorCreate",		SpeechProcessorCreate},
	{"SpeechProcessorDelete",		SpeechProcessorDelete},
	{"SpeechProcessorPortSetCodec",		SpeechProcessorPortSetCodec},
	{"SpeechProcessorSetComfortNoise",	SpeechProcessorSetComfortNoise},
	{"SpeechProcessorAttachToEndpoint",	SpeechProcessorAttachToEndpoint},
	{"EndpointAttachToSpeechProcessor",	EndpointAttachToSpeechProcessor},
	{"SpeechProcessorDettach",		SpeechProcessorDettach},
	{"SpeechProcessorStartRecognition",	SpeechProcessorStartRecognition},
	{"SpeechProcessorStopRecognition",	SpeechProcessorStopRecognition},
	{"SpeechProcessorStartSynthesis",	SpeechProcessorStartSynthesis},
	{"SpeechProcessorStopSynthesis",	SpeechProcessorStopSynthesis},
	{"SpeechProcessorSay",			SpeechProcessorSay},
	{"SpeechProcessorStopSpeaking",		SpeechProcessorStopSpeaking},
	{NULL,NULL}
};


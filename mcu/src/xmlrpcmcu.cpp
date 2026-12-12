#include "addressprofiles.h"
#include <string>
#include <vector>
#include <string.h>

#include "xmlhandler.h"
#include "mcu.h"
#include "rtpsession.h"

//CreateConference
xmlrpc_value* CreateConference(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;
	UTF8Parser tagParser;
	 //Parseamos
	char *str;
	int vad = 0;

	int rate = 16000;
	int queueId = 0;
	
	xmlrpc_parse_value(env, param_array, "(siii)", &str, &vad, &rate, &queueId);
	//Comprobamos si ha habido error
	if(env->fault_occurred)
	{
		xmlrpc_env_clean(env);
		xmlrpc_env_init(env);
		// Try with one less param (older API version)
		xmlrpc_parse_value(env, param_array, "(sii)", &str, &vad, &queueId);
		rate = 16000;
		if(env->fault_occurred)
		{
			//Send errro
			return xmlerror(env,"Fault occurred: bad argument");
		}
	}
	

	//Parse string
	tagParser.Parse((BYTE*)str,strlen(str));

	//Creamos la conferencia
	int confId = mcu->CreateConference(tagParser.GetWString(),queueId);

	//Si error
	if (!confId>0)
		return xmlerror(env,"Error creating conference");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference deleted before initing");

	//La iniciamos
	int res = conf->Init(vad,rate);

	//Salimos
	if(!res)
		return xmlerror(env,"Could not create conference");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",confId));
}

xmlrpc_value* UpdateConference(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
    	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;
	int vad = 0;
	int rate = 0;

	
	 //Parseamos
	int confId;
	xmlrpc_parse_value(env, param_array, "(iii)", &confId, &vad, &rate);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	if (vad >=0 && vad <= 2) conf->SetVADMode(vad);

	//Devolvemos el resultado
	return xmlok(env);
}
xmlrpc_value* DeleteConference(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;

	 //Parseamos
	int confId;
	xmlrpc_parse_value(env, param_array, "(i)", &confId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Delete conference 
	if (!mcu->DeleteConference(confId))
		return xmlerror(env,"Conference does not exist");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* GetConferences(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	MCU::ConferencesInfo list;

	//Obtenemos la referencia
	if(!mcu->GetConferenceList(list))
		return xmlerror(env,"Could not retreive conference info list");

	//Create array
	xmlrpc_value* arr = xmlrpc_array_new(env);

	//Process result
	for (MCU::ConferencesInfo::iterator it = list.begin(); it!=list.end(); ++it)
	{
		//Le tag est un std::wstring : le passer tel quel a xmlrpc_build_value("s")
		//le fait lire comme du char*, donc s'arreter au premier octet nul du
		//wchar_t — "c-a8592bc0" ressortait tronque a "c". On serialise en UTF-8
		//avant, comme GetBroadcastPublishedStreams le fait pour ses propres noms.
		char name[1024];
		UTF8Parser utf8name(it->second.name);
		//Serialize
		int len = utf8name.Serialize((BYTE*)name,sizeof(name)-1);
		name[len] = 0;
		//Create array
		xmlrpc_value* val = xmlrpc_build_value(env,"(isi)",it->second.id,name,it->second.numPart);
		//Add it
		xmlrpc_array_append_item(env,arr,val);
		//Release
		xmlrpc_DECREF(val);
	}

	//return
	return xmlok(env,arr);
}

xmlrpc_value* CreateMosaic(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int comp;
	int size;
	xmlrpc_parse_value(env, param_array, "(iii)", &confId,&comp,&size);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");
	 
	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int mosaicId = conf->CreateMosaic((Mosaic::Type)comp,size);

	//Salimos. L'id 0 est celui, legitime, de la mosaique par defaut : seul un id
	//negatif signale l'echec (type de composition invalide, cf. VideoMixer).
	if(mosaicId < 0)
		return xmlerror(env,"Could not create mosaic");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",mosaicId));
}

xmlrpc_value* SetMosaicOverlayImage(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int mosaicId;
	char *filename;
	xmlrpc_parse_value(env, param_array, "(iis)", &confId,&mosaicId,&filename);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetMosaicOverlayImage(mosaicId,filename);

	//Salimos
	if(!res)
		return xmlerror(env,"Could set overlay image");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",mosaicId));
}

xmlrpc_value* ResetMosaicOverlay(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int mosaicId;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId,&mosaicId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->ResetMosaicOverlay(mosaicId);

	//Salimos
	if(!res)
		return xmlerror(env,"Could reset overlay image");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",mosaicId));
}
xmlrpc_value* DeleteMosaic(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int mosaicId;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId,&mosaicId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->DeleteMosaic(mosaicId);

	//Salimos
	if(!res)
		return xmlerror(env,"Could delete mosaic");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",mosaicId));
}
xmlrpc_value* CreateSidebar(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	xmlrpc_parse_value(env, param_array, "(i)", &confId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int sidebarId = conf->CreateSidebar();

	//Salimos
	if(!sidebarId)
		return xmlerror(env,"Could not create sidebar");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",sidebarId));
}

xmlrpc_value* DeleteSidebar(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int sidebarId;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId,&sidebarId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->DeleteSidebar(sidebarId);

	//Salimos
	if(!res)
		return xmlerror(env,"Could delete sidebar");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",sidebarId));
}

xmlrpc_value* CreateParticipant(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;
	UTF8Parser parser;

	 //Parseamos
	int confId;
	int mosaicId;
	int sidebarId;
	char *name;
	int type;
	int bundle = 0;
	xmlrpc_parse_value(env, param_array, "(isiiii)", &confId,&name,&type,&mosaicId,&sidebarId,&bundle);

	if (env->fault_occurred)
	{
	    // Try without bundle argument
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    bundle = 0;
	    xmlrpc_parse_value(env, param_array, "(isiii)", &confId,&name,&type,&mosaicId,&sidebarId);
	}

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Le transport partagé n'existe que pour un participant RTP.
	if (bundle && type != Participant::RTP)
		return xmlerror(env,"bundle needs an RTP participant");
	 
	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//Parse string
	parser.Parse((BYTE*)name,strlen(name));

	//La borramos
	int partId = conf->CreateParticipant(mosaicId,sidebarId,parser.GetWString(),(Participant::Type)type,bundle != 0);

	//Salimos
	if(!partId)
		return xmlerror(env,"Error creating participant");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",partId));
}

xmlrpc_value* DeleteParticipant(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId,&partId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");
	 
	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->DeleteParticipant(partId);

	//Salimos
	if(!res)
		return xmlerror(env,"Error deleting participant");

	//Devolvemos el resultado
	return xmlok(env);
}
xmlrpc_value* AddConferenceToken(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	char *str;
	xmlrpc_parse_value(env, param_array, "(is)", &confId, &str);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Parse string
	parser.Parse((BYTE*)str,strlen(str));

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	bool res  = conf->AddBroadcastToken(parser.GetWString());

	//Salimos
	if(!res)
		return xmlerror(env,"Could not add pin to broadcast session");

	//Devolvemos el resultado
	return xmlok(env);
}
xmlrpc_value* AddParticipantInputToken(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	char *str;
	xmlrpc_parse_value(env, param_array, "(iis)", &confId, &partId, &str);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Parse string
	parser.Parse((BYTE*)str,strlen(str));

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	bool res  = conf->AddParticipantInputToken(partId,parser.GetWString());

	//Salimos
	if(!res)
		return xmlerror(env,"Could not add pin to participant input");

	//Devolvemos el resultado
	return xmlok(env);
}
xmlrpc_value* AddParticipantOutputToken(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	UTF8Parser parser;
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	char *str;
	xmlrpc_parse_value(env, param_array, "(iis)", &confId, &partId, &str);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Parse string
	parser.Parse((BYTE*)str,strlen(str));

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	bool res  = conf->AddParticipantOutputToken(partId,parser.GetWString());

	//Salimos
	if(!res)
		return xmlerror(env,"Could not add pin to participant output");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* StartBroadcaster(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId, mosaicId, sidebarId;
	xmlrpc_parse_value(env, param_array, "(iii)", &confId, &mosaicId, &sidebarId);

	//Comprobamos si ha habido error
	if (env->fault_occurred)
	{
		xmlrpc_env_clean(env);
        xmlrpc_env_init(env);

	    mosaicId = 0;
	    sidebarId = 0;
	    xmlrpc_parse_value(env, param_array, "(i)", &confId);
	    if (env->fault_occurred)
		xmlerror(env,"Fault occurred");
	}
	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int port = conf->StartBroadcaster(mosaicId,sidebarId);

	//Salimos
	if(!port)
		return xmlerror(env,"Could not start broadcaster");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",port));
}

xmlrpc_value* StopBroadcaster(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	xmlrpc_parse_value(env, param_array, "(i)", &confId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");
	 
	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->StopBroadcaster();
	

	//Salimos
	if(!res)
		return xmlerror(env,"Error stoping broadcaster");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* StartPublishing(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	char *server;
	int port;
	char* app;
	char* stream;
	xmlrpc_parse_value(env, param_array, "(isiss)", &confId,&server,&port,&app,&stream);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//Publish it
	int id = conf->StartPublishing(server,port,app,stream);

	//Salimos
	if(!id)
		return xmlerror(env,"Could not start publisihing broadcast");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",id));
}

xmlrpc_value* StopPublishing(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int id;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId,&id);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//Stop publishing
	int res = conf->StopPublishing(id);

	//Salimos
	if(!res)
		return xmlerror(env,"Error stoping publishing broadcaster");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* SetVideoCodec(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	//Parseamos
	int confId;
	int partId;
	int codec;
	int mode;
	int fps;
	int bitrate;
	int quality;
	int fillLevel;
	int intraPeriod;
	int role;
	Properties properties;
	xmlrpc_value *map;
	xmlrpc_parse_value(env, param_array, "(iiiiiiiSi)", &confId,&partId,&codec,&mode,&fps,&bitrate,&intraPeriod,&map,&role);
	
	if (env->fault_occurred)
	{
	    // Try without role argument
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    role = MediaFrame::VIDEO_MAIN;
	   xmlrpc_parse_value(env, param_array, "(iiiiiiiS)", &confId,&partId,&codec,&mode,&fps,&bitrate,&intraPeriod,&map);
	
	}
	
	//Check if it is new api
	if(!env->fault_occurred)
	{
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
	} else {
		//Clean error
		xmlrpc_env_clean(env);
		xmlrpc_env_init(env);
		//Parse old values,
		xmlrpc_parse_value(env, param_array, "(iiiiiiiii)", &confId,&partId,&codec,&mode,&fps,&bitrate,&quality,&fillLevel,&intraPeriod);
	}

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");
	 
	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetVideoCodec(partId,codec,mode,fps,bitrate,intraPeriod,properties,(MediaFrame::MediaRole)role);

	//Salimos
	if(!res)
		return xmlerror(env,"Video codec not supported.");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* SetAudioCodec(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	int codec;
	xmlrpc_value *map;
	Properties properties;

	xmlrpc_parse_value(env, param_array, "(iiiS)", &confId,&partId,&codec,&map);
	if (env->fault_occurred)
	{
		xmlrpc_env_clean(env);
		xmlrpc_env_init(env);
		// Support for older interface wtihout properties
		xmlrpc_parse_value(env, param_array, "(iii)", &confId,&partId,&codec);
		if (env->fault_occurred)
		{
			return xmlerror(env,"Fault occurred. Invalid arguments");
		}
	}
	else
	{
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
	}
	
	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetAudioCodec(partId,codec, properties);

	//Salimos
	if(!res)
		return xmlerror(env,"Audio codec not supported.");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* SetTextCodec(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	int codec;

	xmlrpc_parse_value(env, param_array, "(iii)", &confId,&partId,&codec);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetTextCodec(partId,codec);

	//Salimos
	if(!res)
		return xmlerror(env,"Text codec not supported.");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* SetAppCodec(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	int codec;

	xmlrpc_parse_value(env, param_array, "(iii)", &confId,&partId,&codec);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetAppCodec(confId, partId,codec);

	//Salimos
	if(!res)
		return xmlerror(env,"app codec not supported.");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* SetCompositionType(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int mosaicId;
	int comp;
	int size;
	xmlrpc_parse_value(env, param_array, "(iiii)", &confId,&mosaicId,&comp,&size);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");
	 
	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetCompositionType(mosaicId,(Mosaic::Type)comp,size);

	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* SetParticipantMosaic(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	int mosaicId;
	xmlrpc_parse_value(env, param_array, "(iii)", &confId,&partId,&mosaicId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetParticipantMosaic(partId,mosaicId);

	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* CreateVideoStream(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	int confId;
	int partId;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId,&partId);

	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	int role = 0;
	int sourceId = 0;
	if (!conf->CreateVideoStream(partId,role,sourceId))
		return xmlerror(env,"Error creating video stream");

	return xmlok(env,xmlrpc_build_value(env,"(ii)",role,sourceId));
}

xmlrpc_value* DeleteVideoStream(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	int confId;
	int partId;
	int role;
	xmlrpc_parse_value(env, param_array, "(iii)", &confId,&partId,&role);

	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	if (!conf->DeleteVideoStream(partId,role))
		return xmlerror(env,"Error");

	return xmlok(env);
}

xmlrpc_value* SetVideoStreamMosaic(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	int confId;
	int partId;
	int role;
	int mosaicId;
	xmlrpc_parse_value(env, param_array, "(iiii)", &confId,&partId,&role,&mosaicId);

	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	if (!conf->SetVideoStreamMosaic(partId,role,mosaicId))
		return xmlerror(env,"Error");

	return xmlok(env);
}

xmlrpc_value* GetVideoStreamSource(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	int confId;
	int partId;
	int role;
	xmlrpc_parse_value(env, param_array, "(iii)", &confId,&partId,&role);

	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	int sourceId = conf->GetVideoStreamSource(partId,role);
	if (!sourceId)
		return xmlerror(env,"Video stream does not exist");

	return xmlok(env,xmlrpc_build_value(env,"(i)",sourceId));
}

xmlrpc_value* SetParticipantSidebar(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	int sidebarId;
	xmlrpc_parse_value(env, param_array, "(iii)", &confId,&partId,&sidebarId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetParticipantSidebar(partId,sidebarId);

	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* SetMosaicSlot(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int mosaicId;
	int num;
	int id;
	xmlrpc_parse_value(env, param_array, "(iiii)", &confId,&mosaicId,&num,&id);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");
	 
	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//Set slot
	int res = conf->SetMosaicSlot(mosaicId,num,id);

	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* AddMosaicParticipant(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int mosaicId;
	int partId;
	xmlrpc_parse_value(env, param_array, "(iii)", &confId,&mosaicId,&partId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//Set slot
	int res = conf->AddMosaicParticipant(mosaicId,partId);

	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* RemoveMosaicParticipant(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int mosaicId;
	int partId;
	xmlrpc_parse_value(env, param_array, "(iii)", &confId,&mosaicId,&partId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//Set slot
	int res = conf->RemoveMosaicParticipant(mosaicId,partId);

	//Salimos
	if(res < 0)
		return xmlerror(env,"Error: no such participant");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* AddSidebarParticipant(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int sidebarId;
	int partId;
	xmlrpc_parse_value(env, param_array, "(iii)", &confId,&sidebarId,&partId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//Set slot
	int res = conf->AddSidebarParticipant(sidebarId,partId);

	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* RemoveSidebarParticipant(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int sidebarId;
	int partId;
	xmlrpc_parse_value(env, param_array, "(iii)", &confId,&sidebarId,&partId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//Set slot
	int res = conf->RemoveSidebarParticipant(sidebarId,partId);

	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* CreatePlayer(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;
	UTF8Parser parser;
	
	 //Parseamos
	int confId;
	int privateId;
	char *name;
	xmlrpc_parse_value(env, param_array, "(iis)", &confId,&privateId,&name);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//Parse string
	parser.Parse((BYTE*)name,strlen(name));

	//La borramos
	int playerId = conf->CreatePlayer(privateId,parser.GetWString());

	//Salimos
	if(!playerId)
		return xmlerror(env,"Could not create player in conference");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",playerId));
}

xmlrpc_value* DeletePlayer(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int playerId;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId,&playerId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->DeletePlayer(playerId);

	//Salimos
	if(!res)
		return xmlerror(env,"Could not delete player from conference");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* StartPlaying(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int playerId;
	char *filename;
	int loop;
	xmlrpc_parse_value(env, param_array, "(iisi)", &confId, &playerId, &filename, &loop);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->StartPlaying(playerId,filename,loop);

	//Salimos
	if(!res)
		return xmlerror(env,"Could not start playback");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* StopPlaying(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int playerId;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId,&playerId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->StopPlaying(playerId);

	//Salimos
	if(!res)
		return xmlerror(env,"Could not stop play back in conference");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* StartRecordingParticipant(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int playerId;
	char *filename;
	xmlrpc_parse_value(env, param_array, "(iis)", &confId, &playerId, &filename);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->StartRecordingParticipant(playerId,filename);

	//Salimos
	if(!res)
		return xmlerror(env,"Could not start playback");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* StopRecordingParticipant(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int playerId;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId,&playerId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->StopRecordingParticipant(playerId);

	//Salimos
	if(!res)
		return xmlerror(env,"Could not stop play back in conference");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* StartRecordingBroadcaster(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	char *filename;
	int mosaicId;
	int sidebarId;
	
	xmlrpc_parse_value(env, param_array, "(isii)", &confId, &filename,&mosaicId, &sidebarId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->StartRecordingBroadcaster(filename,mosaicId,sidebarId);

	//Salimos
	if(!res)
		return xmlerror(env,"Could not record broadcast");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* StopRecordingBroadcaster(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	xmlrpc_parse_value(env, param_array, "(i)", &confId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->StopRecordingBroadcaster();

	//Salimos
	if(!res)
		return xmlerror(env,"Could not stop recording in conference");

	//Devolvemos el resultado
	return xmlok(env);
}
xmlrpc_value* SendFPU(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId, &partId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SendFPU(partId);

	//Salimos
	if(!res)
		return xmlerror(env,"Could not start playback");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* SetMute(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	int media;
	int isMuted;
	xmlrpc_parse_value(env, param_array, "(iiii)", &confId, &partId, &media, &isMuted);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetMute(partId,(MediaFrame::Type)media,isMuted);

	//Salimos
	if(!res)
		return xmlerror(env,"Could not set mute: participant not found");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* GetParticipantStatistics(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId, &partId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//Get statistics
	MultiConf::ParticipantStatistics *partStats = conf->GetParticipantStatistic(partId);

	//Salimos
	if(!partStats)
		return xmlerror(env,"Participant not found");

	//Create array
	xmlrpc_value* arr = xmlrpc_array_new(env);
	
	//Process result
	for (MultiConf::ParticipantStatistics::iterator it = partStats->begin(); it!=partStats->end(); ++it)
	{
		//Get media
		std::string media = it->first;
		//Get stats
		MediaStatistics stats = it->second;
		//Create array
		xmlrpc_value* val = xmlrpc_build_value(env,"(siiiiiii)",media.c_str(),stats.isReceiving,stats.isSending,stats.lostRecvPackets,stats.numRecvPackets,stats.numSendPackets,stats.totalRecvBytes,stats.totalSendBytes);
		//Add it
		xmlrpc_array_append_item(env,arr,val);
		//Release
		xmlrpc_DECREF(val);
	}

        delete partStats;
	//return
	return xmlok(env,arr);
}

xmlrpc_value* GetMosaicPositions(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;
	std::list<int> positions;

	 //Parseamos
	int confId;
	int mosaicId;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId, &mosaicId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//Get statistics
	conf->GetMosaicPositions(mosaicId,positions);

	//Create array
	xmlrpc_value* arr = xmlrpc_array_new(env);

	//Process result
	for (std::list<int>::iterator it = positions.begin(); it!=positions.end(); ++it)
	{
		//Create array
		xmlrpc_value* val = xmlrpc_build_value(env,"i",*it);
		//Add it
		xmlrpc_array_append_item(env,arr,val);
		//Release
		xmlrpc_DECREF(val);
	}

	//return
	return xmlok(env,arr);
}
xmlrpc_value* MCUEventQueueCreate(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
        MCU *mcu = (MCU *)user_data;

	//Create the event queue
	int queueId = mcu->CreateEventQueue();

	//Si error
	if (!queueId>0)
		return xmlerror(env,"Could not create event queue");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",queueId));
}

xmlrpc_value* MCUEventQueueDelete(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
        MCU *mcu = (MCU *)user_data;

	 //Parseamos
	int queueId;
	xmlrpc_parse_value(env, param_array, "(i)", &queueId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Delete event queue
	if (!mcu->DeleteEventQueue(queueId))
		return xmlerror(env,"Event queue does not exist");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* StartSending(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	int media;
	char *sendIp;
	int role;
	int sendPort;
	xmlrpc_value *rtpMap;
	//Profil d'adressage (NETWORK-CONFIGURATION.md) : DERNIER parametre, et facultatif.
	//Absent => profil par defaut, soit exactement le comportement d'avant.
	//XML-RPC est positionnel : la fin de liste est la seule place qui ne casse
	//aucun appelant.
	const char *profile = NULL;
	xmlrpc_parse_value(env, param_array, "(iiisiSis)", &confId,&partId,&media,&sendIp,&sendPort,&rtpMap,&role,&profile);

	if (env->fault_occurred)
	{
	    // Try without the addressing profile (controleur anterieur)
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    profile = NULL;
	    xmlrpc_parse_value(env, param_array, "(iiisiSi)", &confId,&partId,&media,&sendIp,&sendPort,&rtpMap,&role);
	}

	if (env->fault_occurred)
	{
	    // Try without role argument
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    role = MediaFrame::VIDEO_MAIN;
	    profile = NULL;
	    xmlrpc_parse_value(env, param_array, "(iiisiS)", &confId,&partId,&media,&sendIp,&sendPort,&rtpMap);
	
	}

	//Aucun format n'a pris : les sorties du parse sont NON INITIALISEES, et les
	//lire est ce qui suit immediatement. Sans cette garde on suivait des
	//pointeurs sauvages, puis on construisait la reponse sur un env en faute —
	//ce qui ASSERE dans xmlrpc-c et abort() le processus (recette 2026-09-02).
	if (env->fault_occurred)
		return xmlerror(env,"Fault occurred");
	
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
		map[atoi(type)] = codec;
		//Decrement ref counter
		xmlrpc_DECREF(key);
		xmlrpc_DECREF(val);
	}

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Start sending: bad arguments.");

		//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//Profil d'adressage d'abord : il decide de l'adresse liee, donc de
	//l'interface d'emission. Un profil inconnu, indisponible, ou en desaccord
	//avec celui deja fixe sur cette jambe est un ECHEC — retomber en silence sur
	//le defaut emettrait par la mauvaise interface, et personne ne le verrait
	//avant l'absence de media chez le pair.
	{
		std::string error;
		if (!conf->SetAddressProfile(partId,(MediaFrame::Type)media,profile,error,(MediaFrame::MediaRole)role))
			return xmlerror(env,(char*)error.c_str());
	}

	//La borramos
	int res = conf->StartSending(partId,(MediaFrame::Type)media,sendIp,sendPort,map,(MediaFrame::MediaRole)role);

	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* SetRTPProperties(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	int media;
	int role ;
	
	xmlrpc_value *map;
	
	    xmlrpc_parse_value(env, param_array, "(iiiSi)", &confId,&partId,&media,&map,&role);
	
	if(env->fault_occurred)
	{
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    confId 	= 0;
	    partId 	= 0;
		media 	= 0;
		role = MediaFrame::VIDEO_MAIN;
		xmlrpc_parse_value(env, param_array, "(iiiS)", &confId,&partId,&media,&map);
	
	    if(env->fault_occurred)	
		return xmlerror(env,"bad arguments");
	}
	
	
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

		//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetRTPProperties(partId,(MediaFrame::Type)media,properties, (MediaFrame::MediaRole) role);

	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* SetParticipantOrMosaicImage(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId, partId, mosaicId, imageRole;
	char *filename;
	xmlrpc_parse_value(env, param_array, "(iiisi)", &confId,&mosaicId, &partId,&filename, &imageRole);

		//Comprobamos si ha habido error
	if(env->fault_occurred)
	{
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    mosaicId = -1;
	    imageRole = 0; // background
	    xmlrpc_parse_value(env, param_array, "(iis)", &confId,&partId,&filename);
	    if(env->fault_occurred)	
		return xmlerror(env,"bad arguments");
	}
		//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//Get the rtp map
	//La borramos
	int res;
	switch (imageRole)
	{
	     case 0:
		res = conf->SetParticipantBackground(partId,filename);
		break;
		
	     case 1:
	        res = conf->SetParticipantOverlay(mosaicId, partId,filename);
		break;

	     default:
	        res = -1; // Unsupported
	}

	//Salimos
	if(!res)
		return xmlerror(env,"Error: no such participant in mediaserver or non existant file");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",res));
}

xmlrpc_value* SetParticipantDisplayName(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	//Ordre RÉEL sur le câble : (confId, mosaicId, partId, name, scriptCode) —
	//mosaicId AVANT partId, comme SetParticipantBackground. Les anciens noms de
	//variables locales étaient inversés et ont induit la doc en erreur (cf.
	//MCU-API.md) ; le comportement, lui, a toujours été celui-ci.
	int confId;
	int mosaicId;
	int partId;
	char *name;
	int scriptCode;

	xmlrpc_parse_value(env, param_array, "(iiisi)", &confId, &mosaicId, &partId, &name, &scriptCode);

		//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"bad arguments");

		//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	int res;

	if (strlen(name) > 0 )
	    res = conf->SetParticipantDisplayName(mosaicId, partId, name,scriptCode);
	else
	    res = conf->SetParticipantDisplayName(mosaicId, partId, NULL,scriptCode);

	//Salimos
	if(!res)
		return xmlerror(env,"Error: no such participant in mediaserver or non existant file");

	//Devolvemos el resultado
	return xmlok(env,xmlrpc_build_value(env,"(i)",res));
}

xmlrpc_value* SetLocalCryptoSDES(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	//Parseamos
	int confId;
	int partId;

	int media, role;
	char *suite;
	char *key;
	xmlrpc_parse_value(env, param_array, "(iiissi)", &confId,&partId,&media,&suite,&key, &role);

	//Comprobamos si ha habido error
	if (env->fault_occurred)
	{
	    // Try without role argument
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    role = MediaFrame::VIDEO_MAIN;
	    xmlrpc_parse_value(env, param_array, "(iiiss)", &confId,&partId,&media,&suite,&key);
	}
	
	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetLocalCryptoSDES(partId,(MediaFrame::Type)media,suite,key,
					   (MediaFrame::MediaRole) role);

	//Salimos
	if(!res)

		return xmlerror(env,"Error");

	//Devolvemos el resultado

	return xmlok(env);
}
xmlrpc_value* SetRemoteCryptoSDES(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	//Parseamos
	int confId;
	int partId;
	int media, role,keyRank;
	char *suite;
	char *key;
	xmlrpc_value *rtpMap;
	xmlrpc_parse_value(env, param_array, "(iiissii)", &confId,&partId,&media,&suite,&key, &role,&keyRank);

	//Comprobamos si ha habido error
	if (env->fault_occurred)
	{
	    // Try without role argument
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    role = MediaFrame::VIDEO_MAIN;
		keyRank=0;
	    xmlrpc_parse_value(env, param_array, "(iiiss)", &confId,&partId,&media,&suite,&key);
	}
	
	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetRemoteCryptoSDES(partId,(MediaFrame::Type) media, 
					    suite, key, (MediaFrame::MediaRole) role,keyRank);

	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* SetRemoteCryptoDTLS(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	//Parseamos
	int confId;
	int partId;
	int media;
	int role;

	char *setup;
	char *hash;
	char *fingerprint;
	xmlrpc_parse_value(env, param_array, "(iiiisss)", &confId,&partId,&media,&role, &setup,&hash,&fingerprint);

	//Comprobamos si ha habido error
	if (env->fault_occurred)
	{
	    Log("SetRemoteCryptoDTLS: trying parse older version of command.\n");
	    // Try without role argument
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    role = MediaFrame::VIDEO_MAIN;
	    xmlrpc_parse_value(env, param_array, "(iiisss)", &confId,&partId,&media, &setup,&hash,&fingerprint);
	}

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

		//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetRemoteCryptoDTLS(partId,(MediaFrame::Type)media,setup,hash,fingerprint,(MediaFrame::MediaRole)role);

	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* GetLocalCryptoDTLSFingerprint(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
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
	if ( ! fingerprint.empty() )
	{
		xmlrpc_value* arr = xmlrpc_build_value(env,"(s)",fingerprint.c_str());

		//return
		return xmlok(env,arr);
	}
	else
	{
		return xmlerror(env, "Failed to get DTLS fingerprint.");
	}
}
xmlrpc_value* SetLocalSTUNCredentials(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	//Parseamos
	int confId;
	int partId;
	int media, role;
	char *username;
	char *pwd;
	xmlrpc_value *rtpMap;
	xmlrpc_parse_value(env, param_array, "(iiissi)", &confId,&partId,&media,&username,&pwd, &role);

	if (env->fault_occurred)
	{
	    // Try without role argument
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    role = MediaFrame::VIDEO_MAIN;
	    xmlrpc_parse_value(env, param_array, "(iiiss)", &confId,&partId,&media,&username,&pwd );
	}
	
	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

		//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetLocalSTUNCredentials(partId,(MediaFrame::Type)media,username,pwd,
						(MediaFrame::MediaRole) role );

	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* SetRemoteSTUNCredentials(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	//Parseamos
	int confId;
	int partId;
	int media, role;
	char *username;
	char *pwd;
	xmlrpc_value *rtpMap;
	xmlrpc_parse_value(env, param_array, "(iiissi)", &confId,&partId,&media,&username,&pwd,&role);

	if (env->fault_occurred)
	{
	    // Try without role argument
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    role = MediaFrame::VIDEO_MAIN;
	    xmlrpc_parse_value(env, param_array, "(iiiss)", &confId,&partId,&media,&username,&pwd );
	}

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return 0;

		//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetRemoteSTUNCredentials(partId,(MediaFrame::Type)media,username,pwd,
						 (MediaFrame::MediaRole) role );

	//Salimos
	if(!res)
		return xmlerror(env,"Error");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* StopSending(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	int media;
	int role;
	
	xmlrpc_parse_value(env, param_array, "(iiii)", &confId,&partId,&media,&role);
	
	
	if (env->fault_occurred)
	{
	    // Try without role argument
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    role = MediaFrame::VIDEO_MAIN;
		xmlrpc_parse_value(env, param_array, "(iii)", &confId,&partId,&media);
	
	}
	
	//Comprobamos si ha habido error
	if(env->fault_occurred)
		xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->StopSending(partId,(MediaFrame::Type)media,(MediaFrame::MediaRole)role);

	//Salimos
	if(!res)
		return xmlerror(env,"Error stoping sending video");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* StartReceiving(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	int media;
	int role;
	int proto;
	int recPort = 0;
	xmlrpc_value *rtpMap;
	//P8a : `offer` (7e param) porte les attributs codec de l'offre — aujourd'hui son
	//seul membre est "fmtp", une struct PT -> parametres. Struct plutot que fmtp nu
	//pour que le negociateur puisse en demander plus sans un enieme parametre
	//positionnel et son repli de signature.
	xmlrpc_value *offer = NULL;
	//Profil d'adressage (NETWORK-CONFIGURATION.md) : DERNIER parametre, facultatif.
	const char *profile = NULL;
	xmlrpc_parse_value(env, param_array, "(iiiSiiSs)", &confId,&partId,&media,&rtpMap,&role,&proto,&offer,&profile);

	if (env->fault_occurred)
	{
	    // Try without the addressing profile (controleur anterieur)
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    profile = NULL;
	    xmlrpc_parse_value(env, param_array, "(iiiSiiS)", &confId,&partId,&media,&rtpMap,&role,&proto,&offer);
	}

	if (env->fault_occurred)
	{
	    // Try without the offer argument (pre-P8a controller)
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    offer = NULL;
	    profile = NULL;
	    xmlrpc_parse_value(env, param_array, "(iiiSii)", &confId,&partId,&media,&rtpMap,&role,&proto);
	}

	if (env->fault_occurred)
	{
	    // Try without role argument
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    proto = MediaFrame::TCP;
	    offer = NULL;
	    profile = NULL;
		xmlrpc_parse_value(env, param_array, "(iiiSi)", &confId,&partId,&media,&rtpMap,&role);

	}

	//Aucun format n'a pris : les sorties du parse sont NON INITIALISEES, et les
	//lire est ce qui suit immediatement. Sans cette garde on suivait des
	//pointeurs sauvages, puis on construisait la reponse sur un env en faute —
	//ce qui ASSERE dans xmlrpc-c et abort() le processus (recette 2026-09-02).
	if (env->fault_occurred)
		return xmlerror(env,"Fault occurred");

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
		map[atoi(type)] = codec;
		//Decrement ref counter
		xmlrpc_DECREF(key);
		xmlrpc_DECREF(val);
	}

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//P8a : le fmtp de l'offre, extrait du membre "fmtp" de `offer` (struct PT ->
	//parametres, les parametres SEULS sans "a=fmtp:<pt> "). Absent ou mal forme =>
	//map vide, et le serveur annonce alors sa propre config.
	std::map<int,std::string> offerFmtp;
	if (offer)
	{
		xmlrpc_value* fmtpStruct = NULL;
		xmlrpc_struct_find_value(env,offer,"fmtp",&fmtpStruct);
		if (!env->fault_occurred && fmtpStruct)
		{
			int n = xmlrpc_struct_size(env,fmtpStruct);
			for (int i=0;i<n && !env->fault_occurred;i++)
			{
				xmlrpc_value *key, *val;
				const char *ptStr, *params;
				xmlrpc_struct_read_member(env,fmtpStruct,i,&key,&val);
				xmlrpc_parse_value(env,key,"s",&ptStr);
				xmlrpc_parse_value(env,val,"s",&params);
				if (!env->fault_occurred)
					offerFmtp[atoi(ptStr)] = params;
				xmlrpc_DECREF(key);
				xmlrpc_DECREF(val);
			}
			xmlrpc_DECREF(fmtpStruct);
		}
		//Un `offer` illisible ne coute pas l'appel : on repart sur la config locale.
		if (env->fault_occurred)
		{
			xmlrpc_env_clean(env);
			xmlrpc_env_init(env);
			offerFmtp.clear();
			Log("StartReceiving: unreadable offer struct, negotiating against our own config\n");
		}
	}

	//La borramos. `negotiatedFmtp` non NULL demande la variante negociee : la map
	//installee est la map FILTREE, et `map` est reecrite avec elle.
	//Profil d'adressage AVANT d'ouvrir la reception : c'est lui qui decide de
	//l'adresse liee, donc du port publie juste apres — le relier ensuite
	//changerait un port que le controleur aurait deja mis dans son SDP.
	{
		std::string error;
		if (!conf->SetAddressProfile(partId,(MediaFrame::Type)media,profile,error,(MediaFrame::MediaRole)role))
			return xmlerror(env,(char*)error.c_str());
	}

	std::map<int,std::string> negotiatedFmtp;
	int recVideoPort = conf->StartReceiving(partId,(MediaFrame::Type)media,map,(MediaFrame::MediaRole)role,confId,(MediaFrame::MediaProtocol)proto,
	                                        &offerFmtp,&negotiatedFmtp);


	//Salimos
	if(!recVideoPort)
		return xmlerror(env,"Could not start receiving media.");

	//L'adresse annoncée dans le SDP du contrôleur. L'API de conférence n'a pas
	//d'équivalent de GetMediaCandidates, si bien que le contrôleur devait la tenir
	//dans sa propre configuration — dupliquée, et fausse dès que le serveur bougeait.
	//Elle est ici la même que celle des candidats JSR-309, réglée par --public-ip.
	//Adresse du PROFIL de cette jambe : la meme que l'adresse globale tant que
	//le controleur n'en demande pas d'autre, celle du profil sinon (NATee s'il y
	//a lieu). Une seule source, toujours celle du serveur.
	const IPAddress announced = conf->GetAnnouncedAddress(partId,(MediaFrame::Type)media,(MediaFrame::MediaRole)role);
	const std::string announcedStr = announced.IsSet() ? announced.ToString() : std::string(RTPSession::GetAnnouncedIp());
	const char* announcedIp = announcedStr.c_str();

	//Garde-fou : main() refuse de démarrer sans adresse annonçable, donc ceci ne
	//peut arriver que depuis un point d'entrée qui aurait sauté ce contrôle.
	if (!announcedIp || !*announcedIp)
		return xmlerror(env,"No announced IP: start the server with --public-ip.");

	Log("StartReceiving recVideoPort=%i ip=%s\n",recVideoPort,announcedIp);

	//Devolvemos el resultado. returnVal[0] reste le port (les clients qui ne lisent
	//que lui sont inchangés) ; l'IP est ajoutée en returnVal[1] ; le fmtp négocié en
	//returnVal[2] (P8a). Purement additif : mcuGold lit l'index 0, un contrôleur
	//pré-S4 les index 0-1, et un contrôleur pré-P8a ignore simplement le troisième.
	//
	//Contrat de returnVal[2] : TOUT PT accepté est une clé, y compris les codecs
	//SANS fmtp (valeur vide) ; un PT absent a été filtré. La présence de la clé EST
	//le signal d'acceptation — c'est la seule source dont le contrôleur dispose pour
	//connaître l'ensemble accepté, donc NE PAS filtrer les valeurs vides ici (ce
	//serait faire disparaître PCMU, PCMA, G722 et T140 de ses SDP).
	xmlrpc_value* fmtpStruct = xmlrpc_struct_new(env);
	for (std::map<int,std::string>::const_iterator it=negotiatedFmtp.begin(); it!=negotiatedFmtp.end(); ++it)
	{
		char ptStr[16];
		snprintf(ptStr,sizeof(ptStr),"%d",it->first);
		xmlrpc_value* v = xmlrpc_string_new(env,it->second.c_str());
		xmlrpc_struct_set_value(env,fmtpStruct,ptStr,v);
		xmlrpc_DECREF(v);
	}

	xmlrpc_value* ret = xmlrpc_build_value(env,"(isS)",recVideoPort,announcedIp,fmtpStruct);
	xmlrpc_DECREF(fmtpStruct);
	return xmlok(env,ret);
}

/**
 * ConfigureParticipantMediaConnection — S5
 *
 * Texte temps réel sur WebSocket pour un participant de conférence : bascule
 * son plan texte du RTP vers un pont WebSocket à la couture du mixeur, et rend
 * l'URL COMPLÈTE que le contrôleur publie dans son SDP (a=ws/a=wss). Miroir,
 * sur cette API, du couple ConfigureMediaConnection + GetMediaCandidates
 * JSR-309 — en un seul appel : l'URL est connue dès la configuration, et le
 * contrôleur n'a pas à connaître la forme du chemin (/mcu/<confId>/<token>).
 *
 * Params (iiiis) : confId, partId, media (TEXT=2 seul accepté), proto (WS=2
 * seul accepté), token (unique par (re)configuration ; une re-négociation en
 * frappe un nouveau, l'ancien cesse de résoudre).
 * Retour (s) : l'URL — schéma ws:// ou wss:// décidé par le SERVEUR
 * (--websocket-secure, même port), jamais par le contrôleur.
 *
 * Après cet appel, StartReceiving/StartSending(TEXT) sur ce participant sont
 * refusés (le texte ne vit plus en RTP) ; le contrôleur n'appelle ni l'un ni
 * l'autre, ni SetTextCodec, pour cette patte.
 */
xmlrpc_value* ConfigureParticipantMediaConnection(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	int confId;
	int partId;
	int media;
	int proto;
	const char *token;
	xmlrpc_parse_value(env, param_array, "(iiiis)", &confId,&partId,&media,&proto,&token);

	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred: bad arguments");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	std::string base = conf->ConfigureParticipantMediaConnection(partId,(MediaFrame::Type)media,(MediaFrame::MediaProtocol)proto,std::string(token));

	if (base.empty())
		return xmlerror(env,"Could not configure media connection");

	char url[512];
	snprintf(url,sizeof(url),"%s/mcu/%d/%s",base.c_str(),confId,token);

	xmlrpc_value* ret = xmlrpc_build_value(env,"(s)",url);
	return xmlok(env,ret);
}

/**
 * SetupParticipantDataChannel
 *
 * Les parametres SCTP de la jambe texte d'un participant, apres l'avoir basculee
 * sur un data channel (ConfigureParticipantMediaConnection avec proto=SCTP=5).
 * Le controleur donne le `a=sctp-port` du pair et repart avec les notres : ce
 * que le serveur sait de lui-meme, c'est a lui qu'on le demande, pas a une
 * constante recopiee dans le controleur.
 *
 * Params (iiii) : confId, partId, media (TEXT=2 seul accepte), remoteSctpPort
 * (0 = le defaut 5000 de RFC 8841).
 * Retour (iii) : notre sctp-port, max-message-size, et le flux du canal — ce
 * dernier a -1 tant que le canal n'est pas ouvert, il ne sert qu'a un a=dcmap.
 */
xmlrpc_value* SetupParticipantDataChannel(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	int confId;
	int partId;
	int media;
	int remoteSCTPPort;
	xmlrpc_parse_value(env, param_array, "(iiii)", &confId,&partId,&media,&remoteSCTPPort);

	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred: bad arguments");

	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	WORD  localSCTPPort  = 0;
	DWORD maxMessageSize = 0;
	int   streamId       = -1;

	if (!conf->SetupParticipantDataChannel(partId,(MediaFrame::Type)media,(WORD)remoteSCTPPort,
					       localSCTPPort,maxMessageSize,streamId))
		return xmlerror(env,"Could not setup data channel");

	xmlrpc_value* ret = xmlrpc_build_value(env,"(iii)",
					       (int) localSCTPPort,(int) maxMessageSize,streamId);
	return xmlok(env,ret);
}

/**
 * StartRTPTimeout — P7/S1
 *
 * Arme ou desarme le chien de garde d'inactivite RTP d'un media d'un
 * participant. Miroir de EndpointStartRTPTimeout cote JSR-309.
 *
 * timeoutMs > 0 (re)configure le seuil ET arme, le chrono partant de MAINTENANT ;
 * 0 desarme. Le controleur arme apres avoir envoye la reponse SDP, ce qui rend
 * detectable le cas « repondu mais aucun media n'est jamais arrive » sans jamais
 * surveiller la phase de sonnerie ; il desarme quand un media passe en garde
 * (hold), sans quoi une mise en attente legitime se lirait comme une patte morte.
 *
 * `role` est optionnel, comme partout ailleurs sur cette API (defaut VIDEO_MAIN).
 */
xmlrpc_value* StartRTPTimeout(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	int media;
	int timeoutMs;
	int role;

	xmlrpc_parse_value(env, param_array, "(iiiii)", &confId,&partId,&media,&timeoutMs,&role);

	if (env->fault_occurred)
	{
	    // Try without role argument
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    role = MediaFrame::VIDEO_MAIN;
	    xmlrpc_parse_value(env, param_array, "(iiii)", &confId,&partId,&media,&timeoutMs);
	}

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//Un timeout negatif vaut desarmement : le controleur n'a pas a connaitre la
	//difference entre 0 et « valeur absurde ».
	int res = conf->StartRTPTimeout(partId,(MediaFrame::Type)media,(DWORD)(timeoutMs>0?timeoutMs:0),(MediaFrame::MediaRole)role);

	//Salimos
	if(!res)
		return xmlerror(env,"Could not arm the RTP timeout.");

	//Devolvemos el resultado
	return xmlok(env);
}

xmlrpc_value* StopReceiving(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	int media;
	int role;
	
	xmlrpc_parse_value(env, param_array, "(iiii)", &confId,&partId,&media,&role);
	
	
	if (env->fault_occurred)
	{
	    // Try without role argument
	    xmlrpc_env_clean(env);
	    xmlrpc_env_init(env);
	    role = MediaFrame::VIDEO_MAIN;
	    xmlrpc_parse_value(env, param_array, "(iii)", &confId,&partId,&media);
	}
	
	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");
	
	//La borramos
	int res = conf->StopReceiving(partId,(MediaFrame::Type)media,(MediaFrame::MediaRole)role);
		

	//Salimos
	if(!res)
		return xmlerror(env,"Error stoping receving video");

	//Devolvemos el resultado
	return xmlok(env);
}

/**
 * GetNetworkProfiles — ce que le serveur peut annoncer, et par ou.
 *
 * Sans elle, un controleur qui doit CHOISIR un profil (StartSending /
 * StartReceiving) n'a d'autre ressource que d'ecrire la liste
 * dans sa propre configuration — et cette copie derive. Le precedent a coute un
 * appel : les codecs supportes n'etant interrogeables par aucune API, elixip a
 * declare H.264/VP8 pendant que le serveur portait AV1, et un appel AV1 est mort
 * en 488 avec un audio parfait des deux cotes (2026-08-12).
 *
 * Retour : un tableau des QUATRE profils, disponibles ou non — l'absence est une
 * information, elle dit au controleur de ne pas la demander.
 *   [ { name, available, announced, bind, default }, ... ]
 * `bind` vaut "" quand le serveur ecoute sur toutes les interfaces.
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

xmlrpc_value* GetSupportedCodecs(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	AudioCodec::Type audioCodecs[] = 
	{
		AudioCodec::PCMA, AudioCodec::PCMU, AudioCodec::GSM,
		AudioCodec::SPEEX16,AudioCodec::G722,AudioCodec::AMR,
		AudioCodec::NELLY8, AudioCodec::NELLY11
	};
	
	 //Parseamos
	int media;
	xmlrpc_parse_value(env, param_array, "(i)", &media);
	xmlrpc_value* arr;

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	switch( (MediaFrame::Type) media)
	{
		case MediaFrame::Audio:
			//Create array
			arr = xmlrpc_array_new(env);
			for (int i=0; i<8; i++)
			{
				xmlrpc_value* val = xmlrpc_build_value(env,"(is)",
								       audioCodecs[i],
								       AudioCodec::GetNameFor( audioCodecs[i] ));
				xmlrpc_array_append_item(env,arr,val);
				//Release
				xmlrpc_DECREF(val);
			}
			break;
			
		// Impleent video and text
		default:
			return xmlerror(env,"Fault occurred: media not supported");
	}
	return xmlok(env,arr);
}

xmlrpc_value* IsCodecSupported(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	 //Parseamos
	int media, codec;
	xmlrpc_parse_value(env, param_array, "(ii)", &media, &codec);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	return xmlok(env,xmlrpc_build_value(env,"(s)",GetNameForCodec( (MediaFrame::Type) media, (DWORD) codec) ));
}

xmlrpc_value* AcceptDocSharingRequest(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId, &partId);
	Log(">AcceptDocSharingRequest  [partId:%d]\n",partId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");
	
	//La borramos
	int res = conf->AcceptDocSharingRequest(confId,partId);
		

	//Salimos
	if(!res)
		return xmlerror(env,"Error accept doc sharing request");

	//Devolvemos el resultado
	return xmlok(env);

	
}

xmlrpc_value* RefuseDocSharingRequest(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId, &partId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->RefuseDocSharingRequest(confId,partId);
		

	//Salimos
	if(!res)
		return xmlerror(env,"Error refuse doc sharing request");

	//Devolvemos el resultado
	return xmlok(env);

	
}

xmlrpc_value* StopDocSharing(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int partId=0;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId, &partId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->StopDocSharing(confId,partId);
		

	//Salimos
	if(!res)
		return xmlerror(env,"Error accept doc sharing request");

	//Devolvemos el resultado
	return xmlok(env);

	
}

xmlrpc_value* SetDocSharingMosaic(xmlrpc_env *env, xmlrpc_value *param_array, void *user_data)
{
	MCU *mcu = (MCU *)user_data;
	std::shared_ptr<MultiConf> conf;

	 //Parseamos
	int confId;
	int mosaicId=0;
	xmlrpc_parse_value(env, param_array, "(ii)", &confId, &mosaicId);

	//Comprobamos si ha habido error
	if(env->fault_occurred)
		return xmlerror(env,"Fault occurred");

	//Obtenemos la referencia
	if(!mcu->GetConferenceRef(confId,conf))
		return xmlerror(env,"Conference does not exist");

	//La borramos
	int res = conf->SetDocSharingMosaic(mosaicId);
		

	//Salimos
	if(!res)
		return xmlerror(env,"Error set doc sharing mosaic");

	//Devolvemos el resultado
	return xmlok(env);

	
}

XmlHandlerCmd mcuCmdList[] =
{
	{"EventQueueCreate",MCUEventQueueCreate},
	{"EventQueueDelete",MCUEventQueueDelete},
	{"CreateConference",CreateConference},
	{"UpdateConference",UpdateConference},
	{"DeleteConference",DeleteConference},
	{"GetConferences",GetConferences},
	{"CreateMosaic",CreateMosaic},
	{"SetMosaicOverlayImage",SetMosaicOverlayImage},
	{"ResetMosaicOverlay",ResetMosaicOverlay},
	{"DeleteMosaic",DeleteMosaic},
	{"CreateSidebar",CreateSidebar},
	{"DeleteSidebar",DeleteSidebar},
	{"CreateParticipant",CreateParticipant},
	{"DeleteParticipant",DeleteParticipant},
	{"StartBroadcaster",StartBroadcaster},
	{"StopBroadcaster",StopBroadcaster},
	{"StartPublishing",StartPublishing},
	{"StopPublishing",StopPublishing},
	{"StartRecordingBroadcaster",StartRecordingBroadcaster},
	{"StopRecordingBroadcaster",StopRecordingBroadcaster},
	{"StartRecordingParticipant",StartRecordingParticipant},
	{"StopRecordingParticipant",StopRecordingParticipant},
	{"SetVideoCodec",SetVideoCodec},
	{"StartSending",StartSending},
	{"StopSending",StopSending},
	{"StartReceiving",StartReceiving},
	{"StopReceiving",StopReceiving},
	{"ConfigureParticipantMediaConnection",ConfigureParticipantMediaConnection},
	{"SetupParticipantDataChannel",SetupParticipantDataChannel},
	{"StartRTPTimeout",StartRTPTimeout},
	{"SetAudioCodec",SetAudioCodec},
	{"SetTextCodec",SetTextCodec},	
	{"SetAppCodec",SetAppCodec},
	{"SetCompositionType",SetCompositionType},
	{"SetMosaicSlot",SetMosaicSlot},
	{"AddConferenceToken",AddConferenceToken},
	{"AddMosaicParticipant",AddMosaicParticipant},
	{"RemoveMosaicParticipant",RemoveMosaicParticipant},
	{"AddSidebarParticipant",AddSidebarParticipant},
	{"RemoveSidebarParticipant",RemoveSidebarParticipant},
	{"CreatePlayer",CreatePlayer},
	{"DeletePlayer",DeletePlayer},
	{"StartPlaying",StartPlaying},
	{"StopPlaying",StopPlaying},
	{"SendFPU",SendFPU},
	{"SetMute",SetMute},
	{"GetParticipantStatistics",GetParticipantStatistics},
	{"AddParticipantInputToken",AddParticipantInputToken},
	{"AddParticipantOutputToken",AddParticipantOutputToken},
	{"SetParticipantMosaic",SetParticipantMosaic},
	{"CreateVideoStream",CreateVideoStream},
	{"DeleteVideoStream",DeleteVideoStream},
	{"SetVideoStreamMosaic",SetVideoStreamMosaic},
	{"GetVideoStreamSource",GetVideoStreamSource},
	{"SetParticipantSidebar",SetParticipantSidebar},
	{"SetParticipantBackground",SetParticipantOrMosaicImage},
	{"SetParticipantOrMosaicImage",SetParticipantOrMosaicImage},
	{"SetParticipantDisplayName",SetParticipantDisplayName},
	{"SetRemoteCryptoSDES",SetRemoteCryptoSDES},
	{"SetLocalCryptoSDES",SetLocalCryptoSDES},
	{"GetLocalCryptoDTLSFingerprint",GetLocalCryptoDTLSFingerprint},
	{"SetRemoteCryptoDTLS",SetRemoteCryptoDTLS},
	{"SetLocalSTUNCredentials",SetLocalSTUNCredentials},
	{"SetRemoteSTUNCredentials",SetRemoteSTUNCredentials},
	{"SetRTPProperties",SetRTPProperties},
	{"GetMosaicPositions",GetMosaicPositions},
	{"GetSupportedCodecs",GetSupportedCodecs},
	{"GetNetworkProfiles",GetNetworkProfiles},
	{"IsCodecSupported",IsCodecSupported},
	{"AcceptDocSharingRequest",AcceptDocSharingRequest},
	{"RefuseDocSharingRequest",RefuseDocSharingRequest},
	{"StopDocSharing",StopDocSharing},
	{"SetDocSharingMosaic",SetDocSharingMosaic},
	{NULL,NULL}
};

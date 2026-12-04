###########################################
# Fichero de configuracion
###########################################
MACHINE := $(shell uname -m)

ifeq ($(MACHINE), x86_64)
libdir=lib64
endif
ifeq ($(MACHINE), i686)
libdir=lib
endif

LOG             = yes
DEBUG           = yes
FLASHSTREAMER   = no
ADDLIBPATH      = ../staticdeps
MEDKITDIR       = ../third_party/fontventa/libmedikit
# et archive pris dans l'arbre du sous-module, plus de dependance a /opt/ives.
# libvad (fvad) est bati de meme, in-tree : l'archive et l'en-tete fvad.h sont
# pris dans l'arbre du sous-module. Voir compile_libvad dans install.ksh.
VADDIR          = ../third_party/libvad/sources
# libmedkit (sous-module) est desormais la source unique des codecs : liaison
# inconditionnelle de libmedkit.a. Le mode sans-medkit a ete supprime (les .o de
# codecs repris par medkit ont ete retires de OBJS). Voir integration_libmedkit.md.
PROTOC		= ../staticdeps/bin/protoc
#DEBUG
#OPTS=-msse -msse2 -msse3 -D__SSE2__
OPTS=-std=gnu++17 -Werror=return-type -Werror=delete-non-virtual-dtor -Werror=int-to-pointer-cast

ifeq ($(GPROF),yes)
        OPTS+= -g -O0 -pg
        LDFLAGS +=  -pg
endif

ifeq ($(DEBUG),yes)
	TAG=debug
	OPTS+= -g -O0
else
	OPTS+= -O3
	TAG=release
endif

#LOG
ifeq ($(LOG),yes)
	OPTS+= -DLOG_
endif

############################################
#Directorios
############################################
BUILD = media/build/$(TAG)
BIN   = ../bin/$(TAG)

############################################
#Objetos
############################################
# G711 fourni par libmedkit (PCMUEncoder/PCMAEncoder, FfAudioEncoder). Repertoire mcu supprime.
# H263/H263+/MPEG4 entierement fournis par libmedkit (FfVideoDecoder/FfVideoEncoder). Repertoire mcu supprime.

JSR309DIR=jsr309
JSR309OBJ=JSR309Event.o WSEndpoint.o DCEndpoint.o RTPEndpoint.o Player.o Endpoint.o  MediaSession.o \
    JSR309Manager.o RTPMultiplexer.o xmlrpcjsr309.o AudioDecoderWorker.o \
    AudioEncoderWorker.o AudioMixerResource.o VideoDecoderWorker.o VideoEncoderWorker.o \
    VideoMixerResource.o RTPMultiplexerSmoother.o Recorder.o AudioTranscoder.o Joinable.o SpeechProcessor.o


# H264 entierement fourni par libmedkit (encoder, decoder, depacketizer). Repertoire mcu supprime.

# Speex fourni par libmedkit (FfAudioEncoder/Decoder, ffmpeg AV_CODEC_ID_SPEEX). Repertoire mcu supprime.


# stunmessage.o / crc32calc.o : fournis par libmedkit.a (medkit/stunmessage.h).
# Le mcu en portait une copie, et libmedikit une autre — morte et perimee. Une
# seule implementation desormais, dans le sous-module.
DOCSHARINGOBJ= remoteratecontrol.o uploadhandler.o http.o appmixer.o

MOTELIDIR=moteli
MOTELIOBJ=rabbitmqmcu.o mcu.pb.o rabbitmqserver.o

# Data channels WebRTC : la pile SCTP (usrsctp), DCEP et le T.140 par dessus.
# Trois couches qui ne connaissent ni ICE, ni DTLS, ni UDP, ni RTP — le porteur
# est une RTPSession, et c'est elle qui les branche (docs/conception/T140-DC).
SCTPDIR=sctp
SCTPOBJ=sctptransport.o datachannel.o t140datachannel.o t140bridge.o

# BFCP : la pile interne du mcu (docs/conception/BFCP-INTERNE/SPEC.md,
# docs/reference/bfcp.md). Contrôle de parole, codec RFC 4582/8855, transports
# TCP et UDP. Il n'y a plus de sous-module BFCP.
BFCPSTACKOBJ=BFCPMessage.o BFCPUser.o BFCPFloorRequest.o BFCPFloorControlServer.o BFCPAttribute.o BFCPTcpTransport.o BFCPUdpTransport.o \
      BFCPAttrBeneficiaryId.o BFCPAttrBeneficiaryInformation.o BFCPAttrErrorCode.o BFCPAttrErrorInfo.o \
      BFCPAttrFloorId.o BFCPAttrFloorRequestId.o BFCPAttrFloorRequestInformation.o BFCPAttrFloorRequestStatus.o \
      BFCPAttrOverallRequestStatus.o BFCPAttrParticipantProvidedInfo.o BFCPAttrRequestedByInformation.o \
      BFCPAttrRequestStatus.o BFCPAttrStatusInfo.o BFCPAttrSupportedAttributes.o BFCPAttrSupportedPrimitives.o \
      BFCPMsgError.o BFCPMsgFloorQuery.o BFCPMsgFloorRelease.o BFCPMsgFloorRequest.o \
      BFCPMsgFloorRequestStatus.o BFCPMsgFloorStatus.o BFCPMsgHello.o BFCPMsgHelloAck.o

OBJS=httpparser.o websocketserver.o websocketconnection.o websockettransport.o mcu.o multiconf.o rtpparticipant.o rtmpparticipant.o videomixer.o audiomixer.o xmlrpcserver.o xmlhandler.o xmlstreaminghandler.o statushandler.o xmlrpcmcu.o rtpsession.o audiostream.o videostream.o pipeaudioinput.o pipeaudiooutput.o pipevideoinput.o pipevideooutput.o
# logo.o : fourni par libmedkit.a (medkit/logo.h). mcu ne compile plus son propre
# logo.cpp pour eviter la double definition au link (picturestreamer/mp4writer de
# libmedkit tirent la classe Logo de l'archive).
OBJS+=mosaic.o mosaiccompositor.o partedmosaic.o asymmetricmosaic.o pipmosaic.o overlay.o amf.o rtmpmessage.o rtmpchunk.o rtmpstream.o rtmpconnection.o  rtmpserver.o broadcaster.o broadcastsession.o rtmpflvstream.o flvrecorder.o FLVEncoder.o xmlrpcbroadcaster.o 
OBJS+=textmixer.o textmixerworker.o textstream.o participanttextws.o pipetextinput.o pipetextoutput.o mp4player.o mp4streamer.o audioencoder.o textencoder.o mp4recorder.o rtmpnetconnection.o rtmpclientconnection.o avcdescriptor.o RTPSmoother.o rtp.o fecdecoder.o sidebar.o \
      vad.o dtls.o VideoTranscoder.o remoterateestimator.o eventstreaminghandler.o videopipe.o redcodec.o shareddocmixer.o mcustatushandler.o dtmfmessage.o transportfeedback.o sentpackethistory.o trendlinedetector.o senderbwe.o

# ipaddress.o : type d'adresse commun v4/v6 (include/ipaddress.h), socle du
# chantier IPv6. Sans dependance sur le reste du mcu : il ne tire que la libc.
OBJS+=ipaddress.o addressprofiles.o interfaceaddresses.o stunclient.o audioresampler.o rtpsessionset.o hwprobe.o textmux.o correctiontracker.o configfile.o mediaserverconfig.o

# Client du speech-server (docs/conception/SPEECH-PROCESSOR/SPEC.md §5) : le
# mcu demande ses jetons en libcurl (-lcurl au lien) et lit le JSON du protocole
# (nlohmann, en-tetes seuls). taskpool, phrasesplitter et mistralhttp sont
# communs avec le serveur, qui les reprend par SPEECHREUSEDOBJS.
SPEECHCLIENTOBJS=taskpool.o phrasesplitter.o mistralhttp.o speechtokenclient.o speechflow.o speechservice.o

OBJS+= $(DOCSHARINGOBJ) $(JSR309OBJ) $(SCTPOBJ) $(BFCPSTACKOBJ) $(SPEECHCLIENTOBJS)
TARGETS=mcu rtmptest

# speech-server (docs/SPEECH-SERVER.md): its own objects stay
# out of OBJS. The server reuses the WebSocket reactor, Abyss and the objects
# it shares with the speech client, nothing from the conference engine.
SPEECHOBJS=speechconfig.o allowlist.o tokenstore.o usage.o backendhealth.o backendprobe.o speechsession.o streaminghandler.o speechstatus.o controlhandler.o mistralrealtime.o asrsession.o pcmconverter.o mistralspeech.o ttssession.o compcheck.o mistralchat.o compsession.o predfilter.o predsession.o
SPEECHREUSEDOBJS=httpparser.o http.o websocketserver.o websocketconnection.o websockettransport.o xmlrpcserver.o ipaddress.o addressprofiles.o taskpool.o phrasesplitter.o mistralhttp.o configfile.o
OBJSSPEECH=$(SPEECHOBJS) $(SPEECHREUSEDOBJS) speechmain.o
BUILDOBJSSPEECH=$(addprefix $(BUILD)/,$(OBJSSPEECH))
TARGETS+=speech-server

ifeq ($(FLASHSTREAMER),yes)
	OBJS+= flash.o xmlrpcflash.o 
	OBJSFS   = flashstreamer.o FlashPlayer.o FlashSoundHandler.o $(OBJS)
	TARGETS += flashstreamer
endif

# VAD : archive du sous-module libvad, batie in-tree par install.ksh. Aucun
# paquet systeme en jeu. Voir docs/reference/vad.md.
VADINCLUDE = -I$(VADDIR)/sources
VADLD = $(VADDIR)/libfvad.a

ifeq ($(MOTELI),yes)
	OPTS+= -DMOTELI=yes
	OBJS+= $(MOTELIOBJ)
	LDFLAGS += -Wl,-Bstatic -lamqpcpp -lrabbitmq -lprotobuf -Wl,-Bdynamic
endif

# ASAN=yes : AddressSanitizer. Pour la classe de defaut que ce depot rencontre le
# plus — corruption de tas dont l'abort tombe tres loin de la cause (typiquement
# dans un free() sans rapport) —, c'est le seul outil qui nomme le fichier et la
# ligne de l'ecriture fautive. Le binaire est ~2x plus lent : utilisable en appel
# reel, contrairement a valgrind.
# Les objets vont dans le MEME repertoire que le build normal : rebatir sans
# ASAN=yes apres, sinon on livre un binaire instrumente.
ifeq ($(ASAN),yes)
	OPTS    += -fsanitize=address -fno-omit-frame-pointer
	LDFLAGS += -fsanitize=address
endif

# TRACE_EXCHANGE=yes : le journal recoit le texte tape et dit de chaque appel
# (SpeechProcessor, speech-server), pour deboguer la synthese. C'est le contenu
# des conversations : jamais sur un serveur en service. Meme piege qu'ASAN sur le
# melange d'objets : `make clean` avant et apres.
ifeq ($(TRACE_EXCHANGE),yes)
	OPTS    += -DTRACE_EXCHANGE
endif

# TSAN=yes : detecteur de courses (ThreadSanitizer). Meme usage qu'ASAN, meme
# piege sur le melange d'objets : passer TAG=tsan pour les isoler du build
# normal (make check TSAN=yes TAG=tsan, qui joue tests/runtests-tsan).
# libmedkit n'est pas instrumentee : une course INTERNE a cette
# bibliotheque ne sera pas vue.
ifeq ($(TSAN),yes)
	OPTS    += -fsanitize=thread -fno-omit-frame-pointer
	LDFLAGS += -fsanitize=thread
endif

OBJSMCU = $(OBJS) main.o
OBJSRTMPTEST = $(OBJS) rtmptest.o
OBJSWSTEST = $(OBJS) wstest.o

BUILDOBJSMCU = $(addprefix $(BUILD)/,$(OBJSMCU))
BUILDOBJSRTMPTEST= $(addprefix $(BUILD)/,$(OBJSRTMPTEST))
BUILDOBJSWSTEST= $(addprefix $(BUILD)/,$(OBJSWSTEST))
BUILDOBJSFS= $(addprefix $(BUILD)/,$(OBJSFS))

###################################
#Compilacion condicional
###################################
VPATH  =  %.o $(BUILD)/
VPATH +=  %.c src/
VPATH +=  %.cpp src/
VPATH +=  %.cpp src/$(JSR309DIR)
VPATH +=  %.cpp src/$(SCTPDIR)
VPATH +=  %.cpp src/bfcp
VPATH +=  %.cpp src/bfcp/attributes
VPATH +=  %.cpp src/bfcp/messages
VPATH +=  %.cpp src/speech

ifeq ($(MOTELI),yes)
    VPATH +=  %.cpp src/$(MOTELIDIR)
    VPATH +=  %.cc src/$(MOTELIDIR)
    VPATH +=  %.proto src/$(MOTELIDIR)
endif

# ImageMagick : Magick++ 7 (AlmaLinux 9) via pkg-config. Fournit le bon -I
# (ImageMagick-7), les -DMAGICKCORE_* requis et les libs Magick++-7.Q16HDRI.
MAGICKCFLAGS    := $(shell pkg-config --cflags Magick++)
MAGICKLIBS      := $(shell pkg-config --libs Magick++)

# usrsctp : pile SCTP en espace utilisateur (paquet systeme, depot EPEL 9), pour
# le texte T.140 sur data channel WebRTC. Elle ne touche aucune socket : on lui
# injecte les datagrammes dechiffres par DTLS et elle en rend par callback, donc
# SCTP sur DTLS sur UDP. usrsctp-devel fournit son pkg-config.
SCTPCFLAGS      := $(shell pkg-config --cflags usrsctp)
SCTPLIBS        := $(shell pkg-config --libs usrsctp)

# Repli explicite et bruyant, comme pour libmedkit : des flags vides donneraient
# une erreur — un en-tete introuvable — sans rapport visible avec sa cause.
ifeq ($(strip $(SCTPLIBS)),)
$(warning pkg-config n'a pas resolu usrsctp : repli sur -lusrsctp.)
$(warning Installer la dependance : ./install.ksh prereq)
SCTPLIBS := -lusrsctp
endif

INCLUDE+= -Iinclude/ -I$(ADDLIBPATH)/include $(VADINCLUDE) $(MAGICKCFLAGS) $(SCTPCFLAGS)

###################################
# libmedkit + ffmpeg, par pkg-config
###################################
# Le sous-module publie libmedkit.pc a la racine de son arbre — chemins absolus
# vers le clone, motif « uninstalled » des autotools — et y declare ffmpeg en
# Requires:, ffvideocodec.h incluant <libavcodec/avcodec.h>. Ses -I et ses -l
# arrivent donc avec : le mcu n'ecrit plus /usr/include/ffmpeg et n'enumere plus
# les -lav*. Batir contre un autre ffmpeg ne demande alors qu'un
# PKG_CONFIG_PATH, ce dont le portage ffmpeg 9 a besoin (voir, a la racine,
# ffmpeg9_migration_plan.md).
#
# Deux modules restent en propre au mcu, que libmedkit n'utilise pas :
# libavfilter (mosaiques) et libavdevice. libpostproc a ete retire : aucune
# source du depot ne l'inclut, et Debian/Ubuntu ne le paquetise pas.
MEDKITPCDIR = $(abspath $(MEDKITDIR))
PKGMODULES  = libmedkit libavfilter libavdevice
PKGCFLAGS  := $(shell PKG_CONFIG_PATH=$(MEDKITPCDIR):$$PKG_CONFIG_PATH pkg-config --cflags $(PKGMODULES) 2>/dev/null)
PKGLIBS    := $(shell PKG_CONFIG_PATH=$(MEDKITPCDIR):$$PKG_CONFIG_PATH pkg-config --libs   $(PKGMODULES) 2>/dev/null)

# libmedkit.pc n'existe qu'une fois le sous-module bati : l'ordre est garanti
# par install.ksh, pas par un `make` lance a la main sur un arbre neuf. Repli
# explicite et bruyant, plutot que des flags vides dont l'erreur — un en-tete
# introuvable — n'aurait aucun rapport visible avec sa cause.
ifeq ($(strip $(PKGLIBS)),)
$(warning pkg-config n'a pas resolu [$(PKGMODULES)] : repli sur les chemins en dur.)
$(warning Batir d'abord le sous-module : make -C $(MEDKITDIR) all ASTERISK=no)
PKGCFLAGS := -I$(MEDKITDIR) -I/usr/include/ffmpeg
PKGLIBS   := $(MEDKITDIR)/libmedkit.a -lavcodec -lswscale -lavformat -lavutil -lswresample -lavfilter -lavdevice
endif

# Les -I de libmedkit passent AVANT -Iinclude/ : les en-tetes du sous-module
# doivent primer, pour que les inclusions <g722/...> / <amr/...> visent le codec
# medkit et non son homonyme dans mcu/src.
INCLUDE := $(PKGCFLAGS) $(INCLUDE)

LDFLAGS+= -L$(ADDLIBPATH)/lib
# libmedkit.a d'abord, puis ce dont elle depend : pour une archive, l'ordre du
# lien decide. pkg-config rend deja -lmedkit avant les -lav*.
LDFLAGS+= $(PKGLIBS)

ifeq ($(MOTELI),yes)
	LDFLAGS += -lamqpcpp -lrabbitmq -lprotobuf
endif

# Lien dynamique sur les paquets systeme AlmaLinux 9, sans alternative. Les
# branches DISTRO (fc / el5 / el6) et FEWSTATICDEPS ont ete supprimees : la
# detection ne reconnaissait meme pas AlmaLinux — elle tombait dans le `else`,
# seul chemin reellement emprunte depuis le portage — et le spec est reserve a
# AlmaLinux 9. Les codecs que ces branches liaient en direct (-lx264, -lvpx,
# -lspeex, -lfdk-aac, -lg722_1, -lopencore-amr*) arrivent tous par libavcodec,
# via libmedkit.
LDFLAGS += -lsrtp2 -lmp4v2 $(MAGICKLIBS) $(SCTPLIBS) -lbz2 -ldl -lz

# xmlrpc-c : paquet systeme (xmlrpc-c-devel, depot crb) lie dynamiquement, bati
# avec le backend libxml2 — xmlParseChunk vient donc de la libxml2 systeme
# (-lxml2), et non des archives expat libxmlrpc_xmlparse/xmltok. OpenSSL : libs
# dynamiques du systeme, plus de build openssl dans staticdeps.
LDXMLFLAGS+= -lxmlrpc_abyss -lxmlrpc_server -lxmlrpc -lxmlrpc_util -lxml2 -lssl -lcrypto -lpthread

LDFLAGS+= $(LDXMLFLAGS)

#For abyss
OPTS 	+= -D_UNIX -D__STDC_CONSTANT_MACROS -fPIC

CFLAGS  += $(INCLUDE) $(OPTS)
CXXFLAGS+= $(INCLUDE) $(OPTS)

# Auto-dependances (evite les crashs par ABI/layout obsolete quand un .h change) :
# gcc emet un .d par objet listant TOUS les headers inclus ; -MP ajoute des cibles
# bidon pour les headers supprimes ; -MT $@ aligne la cible du .d sur le nom nu
# utilise par make (la sortie reelle va dans $(BUILD)). Les .d sont inclus en bas.
DEPFLAGS = -MMD -MP -MF $(BUILD)/$(@:.o=.d) -MT $@

mcu.pb.cc: mcu.proto
	$(PROTOC) --cpp_out=$(PWD) src/moteli/mcu.proto

rabbitmqmcu.o: rabbitmqmcu.cpp rabbitmqmcu.h mcu.pb.cc | $(BUILD)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) -c $< -o $(BUILD)/$@

mcu.pb.o: mcu.pb.cc | $(BUILD)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) -I$(PWD) -c $< -o $(BUILD)/$@

%.o: %.c | $(BUILD)
	$(CC) $(CFLAGS) $(DEPFLAGS) -c $< -o $(BUILD)/$@

%.o: %.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) -c $< -o $(BUILD)/$@

############################################
#Targets
############################################
all: mkdirs $(TARGETS) 

# Les repertoires de sortie sont des cibles-fichiers a part entiere : les cibles
# qui en ont besoin les prennent en prerequis ORDER-ONLY (apres la barre |), de
# sorte que leur mtime — qui change a chaque fichier ecrit dedans — n'entre pas
# dans la comparaison de dates. C'est ce qui evite le relien systematique.
$(BUILD) $(BIN):
	mkdir -p $@

# `mkdirs` reste pour les cibles pas encore converties (all, wstest) : il ne fait
# plus le mkdir lui-meme, il le delegue aux regles ci-dessus.
mkdirs: | $(BUILD) $(BIN)

clean:
	rm -f $(BUILDOBJSMCU)
	rm -f $(BUILDOBJSSPEECH)
	rm -f "$(BIN)/speech-server"
	rm -f $(BUILDOBJSFS)
	rm -f "$(BIN)/mcu"
	rm -f "$(BIN)/flashstreamer"
	rm -f $(BUILD)/*.d
	rm -rf $(BUILD)/tests

install:
	cp $(BUILD)/mcu $(TARGET)/mediaserver

############################################
#MCU
############################################

# `mcu` n'est qu'un alias : le vrai produit est $(BIN)/mcu, et c'est LUI qui doit
# porter la regle. Ecrire `mcu: ...` avec une recette qui produit $(BIN)/mcu
# laissait make chercher un fichier `mcu` dans ce repertoire, ne pas le trouver,
# et donc RELIER a chaque appel meme sans un seul objet recompile.
# Les prerequis restent les noms nus des objets : VPATH les resout vers $(BUILD),
# et c'est la seule forme que la regle de motif %.o sait construire sur un arbre
# neuf (cf. DEPFLAGS -MT $@, qui nomme aussi les cibles a nu).
.PHONY: mcu
mcu: $(BIN)/mcu

# libmedkit.a en prerequis : sans lui, un sous-module rebati ne reliait RIEN ici,
# et l'on testait un binaire portant l'ANCIENNE bibliotheque sans qu'aucun message
# ne le signale. Passe par $(wildcard) : sur un arbre neuf ou le sous-module n'est
# pas encore bati, la dependance disparait au lieu de faire echouer make sur une
# cible sans regle -- le lien, lui, dira ce qui manque.
MEDKITLIB = $(wildcard $(MEDKITDIR)/libmedkit.a)

$(BIN)/mcu: $(OBJSMCU) $(MEDKITLIB) | $(BUILD) $(BIN)
	$(CXX) -o $@ $(BUILDOBJSMCU) $(LDFLAGS) -lcurl $(VADLD)

.PHONY: speech-server
speech-server: $(BIN)/speech-server

# The comp prompt is a versioned text file, compiled in as a raw string.
$(BUILD)/comp_prompt.inc: src/speech/comp_prompt.txt | $(BUILD)
	{ printf 'R"PROMPT('; cat $<; printf ')PROMPT"\n'; } > $@
compsession.o: $(BUILD)/comp_prompt.inc
compsession.o: CXXFLAGS += -I$(BUILD)

$(BUILD)/pred_prompt.inc: src/speech/pred_prompt.txt | $(BUILD)
	{ printf 'R"PROMPT('; cat $<; printf ')PROMPT"\n'; } > $@
predsession.o: $(BUILD)/pred_prompt.inc
predsession.o: CXXFLAGS += -I$(BUILD)

# libswresample/libavutil par pkg-config, comme pour le mcu : un -lavutil nu
# prend le ffmpeg du prefixe systeme (6.1 sur Debian/Ubuntu) alors que les objets
# sont compiles avec les en-tetes de ffmpeg 9 — deux ABI dans un binaire.
SPEECHAVLIBS := $(shell pkg-config --libs libswresample libavutil 2>/dev/null)
ifeq ($(strip $(SPEECHAVLIBS)),)
SPEECHAVLIBS := -lswresample -lavutil
endif

$(BIN)/speech-server: $(OBJSSPEECH) | $(BUILD) $(BIN)
	$(CXX) -o $@ $(BUILDOBJSSPEECH) $(SPEECHAVLIBS) -lcurl $(LDXMLFLAGS)

rtmptest: $(OBJSRTMPTEST)
	$(CXX) -o $(BIN)/$@ $(BUILDOBJSRTMPTEST) $(LDFLAGS) -lcurl

wstest: mkdirs $(OBJSWSTEST)
	$(CXX) -o $(BIN)/$@ $(BUILDOBJSWSTEST) $(LDFLAGS) -lcurl $(VADLD)

flashstreamer: $(OBJSFS) $(OBJS)
	g++ $(GNASHLD) -o $(BIN)/$@ $(BUILDOBJSFS) $(BUILDOBJS) $(GNASHBASE)/backend/.libs/libgnashagg.a  /usr/lib/libagg.a  $(LDFLAGS)


############################################
# Tests automatises (GoogleTest, cf. mcu/tests/README.md)
############################################
# Suite gtest liee contre les objets du mcu ($(OBJS), soit tout sauf main.o /
# rtmptest.o / wstest.o) + gtest systeme. gtest_main fournit main(). REMPLACE les
# harnais manuels rtmptest.cpp (couche chunk RTMP) et wstest.cpp (serveur d'echo
# WebSocket) par des tests autonomes et assertifs.
# Usage : make check   (build + execution)
#         make tests   (build seul -> tests/runtests)
# NB : PAS de -lgtest_main. La suite fournit son propre main() (tests/test_env.cpp),
# qui installe l'environnement global de la suite.
GTEST_CFLAGS := $(shell pkg-config --cflags gtest 2>/dev/null)
GTEST_LIBS   := $(shell pkg-config --libs gtest 2>/dev/null)
TESTSRCS     := $(wildcard tests/*.cpp)
BUILDOBJSTEST = $(addprefix $(BUILD)/,$(OBJS) $(SPEECHOBJS))
# Fixture pcap RTP/RTCP versionnee ; son chemin absolu est injecte (surchargeable :
# make check TEST_PCAP=/chemin/vers.pcap).
TEST_PCAP    ?= $(abspath tests/fixtures/rtp_rtcp.pcap)

# Le binaire de test est lie contre les objets de $(BUILD) : son nom porte donc
# le TAG, sauf pour le build par defaut qui garde le chemin documente. Sans ca,
# `make tests TSAN=yes TAG=tsan` laissait un binaire INSTRUMENTE a l'emplacement
# du binaire normal : le `make check` suivant le trouvait plus recent que les
# objets, ne reliait rien, et rejouait toute la suite sous ThreadSanitizer sans
# le dire (20 minutes de CPU au lieu de 90 s).
TESTBIN = tests/runtests$(if $(filter-out debug,$(TAG)),-$(TAG),)

# One object per test source: touching a test recompiles that file only, and
# `make -j` compiles them in parallel.
TESTBUILD    = $(BUILD)/tests
TESTOBJS     = $(patsubst tests/%.cpp,$(TESTBUILD)/%.o,$(TESTSRCS))
TESTDEFS     = -DTEST_PCAP_FILE='"$(TEST_PCAP)"' \
	-DSPEECH_SERVER_BIN='"$(abspath $(BIN)/speech-server)"' \
	-DSPEECH_FIXTURES_DIR='"$(abspath tests/fixtures/speech)"' \
	-DMEDIASERVER_TOML_EXAMPLE='"$(abspath ../mediaserver.toml)"' \
	-DSPEECH_SERVER_TOML_EXAMPLE='"$(abspath ../speech-server.toml)"'

# The objects that use these macros depend on this file, rewritten only when
# TESTDEFS changes: `make check TEST_PCAP=...` then recompiles them alone.
TESTDEFSFILE = $(TESTBUILD)/defines
ifneq ($(TESTDEFS),$(file <$(TESTDEFSFILE)))
$(shell mkdir -p $(TESTBUILD))
$(file >$(TESTDEFSFILE),$(TESTDEFS))
endif

$(TESTBUILD):
	mkdir -p $@

TESTDEFUSERS = $(patsubst tests/%.cpp,$(TESTBUILD)/%.o,$(shell grep -l -E \
	'TEST_PCAP_FILE|SPEECH_SERVER_BIN|SPEECH_FIXTURES_DIR|_TOML_EXAMPLE' $(TESTSRCS)))
$(TESTDEFUSERS): $(TESTDEFSFILE)

$(TESTBUILD)/%.o: tests/%.cpp | $(TESTBUILD)
	$(CXX) $(CXXFLAGS) $(GTEST_CFLAGS) $(TESTDEFS) -MMD -MP -MF $(@:.o=.d) -MT $@ -c $< -o $@

# $(BUILD) en prerequis ORDER-ONLY, pas `mkdirs` : celui-ci n'etant pas un fichier,
# il etait toujours plus recent que tests/runtests et forcait la recompilation de
# TOUTE la suite gtest a chaque `make check`, meme sans modification.
$(TESTBIN): $(OBJS) $(SPEECHOBJS) $(TESTOBJS) $(MEDKITLIB) | $(BUILD)
	$(CXX) $(CXXFLAGS) $(TESTOBJS) $(BUILDOBJSTEST) \
		-o $(TESTBIN) $(LDFLAGS) -lcurl $(VADLD) $(GTEST_LIBS)

tests: $(TESTBIN)

# tests/test_speech_server.cpp runs the speech-server binary.
# `check` runs the suites in parallel processes (tests/run_parallel.py), a
# suite longer than a batch split into its tests; CHECK_JOBS sets how many
# at a time (default: twice the
# cores, at least 4: the suite mostly waits). The mcu logs go to
# $(TESTBUILD)/run/batch-*.log. `check-serial` runs one process, as before.
CHECK_JOBS ?= $(shell n=`nproc`; if [ $$n -gt 2 ]; then echo `expr $$n \* 2`; else echo 4; fi)
check: $(TESTBIN) $(BIN)/speech-server
	python3 tests/run_parallel.py $(TESTBIN) $(TESTBUILD)/run --jobs $(CHECK_JOBS)

check-serial: $(TESTBIN) $(BIN)/speech-server
	./$(TESTBIN)

# Suite IPv6 (tag :ipv6, cf. tests/test_ipv6.cpp).
# ATTENDUE EN ECHEC tant qu'IPv6 n'est pas implemente : elle n'est PAS jouee par
# `make check`. Les tests sont prefixes DISABLED_ (exclus par defaut) et leurs
# suites prefixees IPv6 (selectionnables par filtre) — d'ou les deux options.
check-ipv6: $(TESTBIN)
	./$(TESTBIN) --gtest_filter='IPv6*' --gtest_also_run_disabled_tests

# Suite contrôle de débit (chantier rate-control, cf. tests/test_rate_control.cpp).
# Joue AUSSI les tests DISABLED_ (caractérisation de défauts levés un a un).
# Les mécanismes sous test sont décrits dans docs/RATE-CONTROL.md.
check-ratecontrol: $(TESTBIN)
	./$(TESTBIN) --gtest_filter='RateControl*' --gtest_also_run_disabled_tests

# Suite transport-cc : le format de fil, l'historique d'emission, l'estimateur
# emetteur (lot 6) et le generateur de rapports d'arrivee (lot 4).
check-senderbwe: $(TESTBIN)
	./$(TESTBIN) --gtest_filter='SenderBWE*:TrendlineDetector*:TransportFeedbackWire*:TransportFeedbackGenerator*:TransportCCWiring*:SentPacketHistoryTest*' --gtest_also_run_disabled_tests

# Suite « transcodeurs sans thread » (jsr309_transcode_sans_thread.md).
# Tableau de bord du chantier : caracterisation, chemins inline audio/video,
# pont, et les scenarios de recette jouables sans appel reel.
check-transcoder: $(TESTBIN)
	./$(TESTBIN) --gtest_filter='TranscoderRecette*:TranscoderCharacterization*:AudioDecoderInline*:VideoDecoderInline*:AudioEncoderInline*:VideoEncoderInline*:AudioBridgingTest*:VideoBridgingTest*'

# Le prompt de comp contre le vrai Mistral (reseau et cle requis, hors check).
check-speech-comp: $(TESTBIN)
	./$(TESTBIN) --gtest_filter='DISABLED_SpeechCompReference*' --gtest_also_run_disabled_tests

check-speech-pred: $(TESTBIN)
	./$(TESTBIN) --gtest_filter='DISABLED_SpeechPredReference*' --gtest_also_run_disabled_tests

.PHONY: tests check check-serial check-ipv6 check-speech-comp check-speech-pred check-ratecontrol check-senderbwe check-transcoder

############################################
# Dependances generees automatiquement (headers -> objets)
############################################
-include $(wildcard $(BUILD)/*.d $(BUILD)/tests/*.d)

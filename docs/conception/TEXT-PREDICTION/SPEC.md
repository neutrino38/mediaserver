# Prédiction de texte dans `speech-server` (`pred`)

> Statut : **lots 0 à 3 faits**. Reste le lot 4 : le client et l'essai
> réel (§11).
> Branche : `feat/text-prediction`. Version cible : 1.20.0.
> Cette SPEC complète la
> [SPEC speech-server](../SPEECH-SERVER/SPEC.md), dont elle reprend les
> règles : jetons, flux WebSocket, configuration, compteurs. Le calcul reste
> fait en ligne par Mistral AI
> ([ADR 005](../../architecture/adr-005-speech-server-mistral-en-ligne.md)).
>
> Vocabulaire. **Bulle** : le message que l'utilisateur est en train de
> taper, pas encore envoyé. **Tour** : une prise de parole, de
> l'utilisateur ou de son interlocuteur. **Suggestion** : une suite de mots
> que le serveur propose pour continuer la bulle. **Jeton** : le droit
> d'ouvrir un flux, demandé par l'application sur le port de contrôle.
> **Application** : le serveur web qui sert les pages et demande les jetons.
> **Client** : le navigateur ou l'application qui ouvre le flux.

## 1. Objectif

Pendant un appel où l'utilisateur tape et où son texte est lu à voix haute,
le serveur propose la suite de sa phrase. L'utilisateur accepte une
suggestion au lieu de la taper.

Exemple. L'interlocuteur dit : « Je peux vous proposer jeudi à dix heures
ou vendredi à quinze heures trente. » L'utilisateur n'a encore rien tapé.
Le serveur propose « Je préfère jeudi à dix », « Vendredi à quinze heures
trente », « C'est parfait pour moi ».

`pred` est la quatrième fonction de `speech-server`, à côté de `asr`, `tts`
et `comp`. Elle suit le même principe que `comp` : l'application demande un
jeton, le client ouvre un flux WebSocket, et chaque demande est
indépendante.

## 2. Périmètre

| Sujet | Dedans | Dehors |
|---|---|---|
| Serveur | la fonction `pred` de `speech-server` | le mediaserver, qui n'ouvre aucun flux `pred` |
| Moteur | Mistral, complétion de chat avec une consigne | modèle local, mode « préfixe » (§4.3) |
| Ce qui est prédit | des suites de 1 à 5 mots | la correction (c'est `comp`) |
| Contexte | la bulle et les derniers tours du dialogue | une description de la situation, les phrases habituelles de l'utilisateur |
| Écran | les règles d'usage recommandées (§7) | le code du client, qui vit hors de ce dépôt |

Le mediaserver n'est pas concerné : une suggestion demande un écran. Les API
XML-RPC `/mcu` et `/jsr309` ne changent pas.

## 3. Les choix, et leur raison

**Une fonction à part, pas un message de plus dans `comp`.** Le rythme
diffère : `comp` corrige des mots terminés, `pred` répond à chaque pause.
L'exploitant doit pouvoir couper `pred` seule, lui donner son modèle et
suivre son coût. `comp` n'est pas modifiée. Le prix : un jeton et un flux de
plus par utilisateur.

**Sans état.** Le client possède le texte : curseur, effacements,
corrections acceptées. Il envoie à chaque demande la bulle et les derniers
tours. Une copie tenue par le serveur dériverait.

**Le dialogue vient du client.** Le serveur ne relie pas un flux `asr` à un
flux `pred`. Le client a déjà les deux moitiés : il a envoyé les messages
de l'utilisateur, et il affiche le texte de l'interlocuteur.

**Mode consigne, pas mode préfixe.** Le modèle reçoit une consigne et rend
un objet JSON. Le mode préfixe de Mistral, où le modèle continue un début
de réponse, est plus rapide mais échoue au milieu d'un mot (§4.3).

**Coupée par défaut.** `limits.maxSessions.pred` vaut 0. Activer `pred`
envoie chez Mistral chaque bulle en cours et les paroles de
l'interlocuteur, et coûte à chaque pause. L'exploitant doit le choisir.

## 4. Ce que la sonde a établi (2026-11-23, clé de test, dev71)

### 4.1 Le corpus

Six appels écrits pour la sonde, 37 messages à taper :
rendez-vous médical, dossier à la CAF, état civil en mairie, carte bancaire
bloquée, fuite d'eau, appel à un proche. Fichier :
`mcu/tests/fixtures/speech/pred/dialogs.json`.

### 4.2 Ce que Mistral accepte

| Point | Constat |
|---|---|
| Mode préfixe (`"prefix": true` sur un message `assistant`) | accepté |
| Plusieurs réponses (`n`) | accepté |
| Probabilités des mots (`logprobs`) | **refusé**, erreur 3051 « Logprobs are not enabled for this model » |
| Mode préfixe sans message système | le modèle répond en assistant (« Plutôt marrant, ta question ! ») au lieu de continuer la phrase |

### 4.3 Une demande à chaque début de mot

La simulation tape chaque message. À chaque début de mot, elle demande 4
suggestions et accepte, d'une touche, les premiers mots justes de l'une
d'elles. Sinon elle tape 2 lettres et redemande.

| Configuration | Frappes économisées | Bon premier mot, bulle vide | Bon mot après 2 lettres | Latence médiane | Latence 95ᵉ centile | Tokens par demande |
|---|---|---|---|---|---|---|
| consigne, `mistral-small-latest`, 6 tours | 61 % | 49 % | 37 % | 0,83 s | 1,36 s | 474 |
| consigne, `mistral-small-latest`, 2 tours | 61 % | 57 % | 42 % | 0,80 s | 1,29 s | 401 |
| consigne, `mistral-small-latest`, sans dialogue | 44 % | 19 % | 25 % | 0,80 s | 1,37 s | 349 |
| préfixe, `mistral-small-latest`, 6 tours | 61 % | 57 % | 5 % | 0,57 s | 1,43 s | 228 |
| préfixe, `mistral-small-latest`, sans dialogue | 30 % | 5 % | 5 % | 0,55 s | 1,09 s | 157 |
| consigne, `ministral-8b-latest`, 6 tours | 27 % | 59 % | 7 % | 0,82 s | 1,23 s | 504 |
| préfixe, `ministral-8b-latest`, 6 tours | 52 % | 32 % | 14 % | 0,38 s | 0,78 s | 223 |

Ce que cela tranche :

- **le dialogue est utile** : de 44 % à 61 %, et de 19 % à 57 % sur une
  bulle vide ;
- **deux tours suffisent** : six ne font pas mieux et coûtent plus ;
- **le mode préfixe casse au milieu d'un mot** : après « ve », il propose
  « veçu » ou « veiné ». Ses réponses se ressemblent aussi beaucoup ;
- **`ministral-8b-latest` ne suit pas la consigne** ;
- **la suggestion entière est rarement juste** : dans 13 à 17 % des
  demandes. L'utilisateur garde surtout les 1 à 3 premiers mots.

### 4.4 Une demande à chaque pause

Seconde simulation, plus proche de l'usage voulu (§7) : une demande quand
la bulle est vide, une à chaque pause (ici, tous les 3 mots tapés), une
après chaque suggestion acceptée. `mistral-small-latest`, 2 tours, une
demande à la fois.

| Mesure | Valeur |
|---|---|
| Frappes économisées | 36 % |
| Demandes par message | 3,3 |
| Demandes avec une suggestion utilisable | 49 % |
| — bulle vide | 57 % |
| — pause de frappe | 68 % |
| — après une suggestion acceptée | 26 % |
| Demandes sans aucune suggestion, ou en erreur | 0 sur 121 |
| Latence médiane / 95ᵉ centile | 0,77 s / 1,5 s |
| Tokens par message | 1 301 |

### 4.5 Les limites de ces chiffres

- Le corpus est écrit pour la sonde, dans un style qu'un modèle prédit
  bien. Les frappes économisées sont une **borne haute**.
- La simulation suppose un utilisateur qui lit tout, sans délai, et qui ne
  se trompe pas.
- À l'inverse, elle refuse une suggestion de même sens mais d'autres mots.
- Chaque configuration a été jouée une seule fois.
- Le modèle ne devine pas les faits personnels : nom, date, adresse.
- Le modèle respecte mal la consigne « deux suites courtes, deux longues » :
  il rend surtout des suites de 3 à 5 mots.

Ces chiffres montrent que rien ne s'oppose à la fonction côté modèle. Ils
ne disent pas si l'utilisateur va plus vite : seul un essai réel le dira
(§11).

## 5. Interface

### 5.1 Jeton et ouverture

Rien de propre à `pred`, sauf le nom de la fonction :

```sh
curl -s -X POST http://speech.example.net:9200/control/token \
     -H 'Content-Type: application/json' -d '{"function": "pred", "ttl": 300}'
```

```
wss://speech.example.net:9201/streaming/pred/<jeton>?lang=fr
```

`lang` est le seul paramètre. Il entre dans la consigne. Les codes HTTP
sont ceux de la SPEC speech-server §7.1. Tant que
`limits.maxSessions.pred` vaut 0, toute ouverture reçoit 429.

Message `ready` :

```json
{ "type": "ready", "function": "pred", "lang": "fr", "rate": 16000 }
```

`rate` est commun aux quatre fonctions. Il ne sert pas à `pred`.

### 5.2 La demande

```json
{ "type": "predict", "id": 12,
  "dialog": [
    { "from": "me",    "text": "Bonjour, je voudrais un rendez-vous." },
    { "from": "other", "text": "Oui, pour quel jour ?" }
  ],
  "text": "Plutôt mar" }
```

| Champ | Règle |
|---|---|
| `id` | obligatoire, nombre ou chaîne choisi par le client ; repris dans la réponse |
| `text` | obligatoire, chaîne de 500 caractères au plus. La bulle, jusqu'au curseur. Peut être vide. Si la bulle est plus longue, le client envoie sa fin |
| `dialog` | facultatif, 4 tours au plus, du plus ancien au plus récent |
| `dialog[].from` | `me` (l'utilisateur) ou `other` (son interlocuteur) |
| `dialog[].text` | chaîne de 500 caractères au plus |

Le serveur transmet au modèle tous les tours reçus. Deux suffisent (§4.3).

### 5.3 La réponse

```json
{ "type": "predicted", "id": 12, "replace": 3,
  "suggestions": ["mardi matin", "mardi après-midi", "mardi"] }
```

- `suggestions` : 0 à 4 suites, la plus probable d'abord, de 1 à 5 mots
  chacune. Une liste vide n'est pas une erreur.
- `replace` : le nombre d'unités UTF-16 à retirer à la fin de `text` avant
  d'insérer la suggestion. C'est la longueur du mot en cours. Il vaut 0
  quand `text` est vide ou finit par un blanc.

Dans l'exemple, `text` finit par « mar ». Le client retire ces 3 unités et
insère « mardi matin ». La bulle devient « Plutôt mardi matin ».

Le serveur calcule `replace` lui-même, sans le demander au modèle : c'est
la longueur de la dernière suite de caractères sans blanc de `text`. Un
modèle ne sait pas compter les caractères (SPEC speech-server §4.2).

### 5.4 Ce que le serveur fait de la réponse du modèle

Le modèle reçoit la consigne versionnée (`mcu/src/speech/pred_prompt.txt`)
et cet objet :

```json
{ "langue": "fr",
  "dialogue": [ { "qui": "moi", "texte": "…" }, { "qui": "autre", "texte": "…" } ],
  "message": "Plutôt mar" }
```

Il rend `{"suites": ["…", "…", "…", "…"]}`. Le serveur relit cette réponse
avant d'en tirer quoi que ce soit :

1. un JSON mal formé est jeté, compté dans `backend.pred.discarded`, et la
   demande reçoit une `error` non fatale `unreadable answer` ;
2. une suite qui répète les derniers mots terminés de `text` perd ces mots.
   Exemple : après « Le pa », le modèle rend « Le paiement a été refusé » ;
   le serveur garde « paiement a été refusé » ;
3. quand `replace` est supérieur à 0, une suite qui ne commence pas par le
   mot en cours est jetée. La comparaison ignore la casse. Le début de la
   suite reprend les caractères tapés : « Pa » + « parce que » donne
   « Parce que » ;
4. une suite est coupée à 5 mots, et à la première fin de ligne ;
5. les suites vides et les doublons (casse ignorée) sont retirés ;
6. il reste au plus 4 suites ;
7. exception au point 3 : un mot en cours qui finit par `,` `.` `;` `:`
   `!` ou `?` est un mot terminé. Le modèle continue alors avec le mot
   suivant. Le serveur garde la suite et la fait précéder du mot en cours
   et d'un blanc. Exemple : après « Bonjour, », le modèle rend « je
   voudrais » ; le serveur rend « Bonjour, je voudrais », avec `replace` à
   8. Ce mot ne compte pas dans les 5 mots du point 4. Si la suite répète
   le mot sans sa ponctuation (« Bonjour je voudrais »), le serveur ne le
   garde qu'une fois.

Sans le point 7, une pause après une virgule ou un point ne donnait aucune
suggestion : le point 3 jetait toutes les suites. Or cette pause est
fréquente. Le contrat du §5.3 ne change pas : le client retire `replace`
unités et insère la suggestion. Un client peut masquer à l'affichage le
début déjà tapé : `replace` donne sa longueur.

Une apostrophe ou un trait d'union ne terminent pas un mot : « l' » se
complète en « l'envoi » par le point 3.

Ces garde-fous servent aussi contre un détournement : le texte de
l'interlocuteur entre dans la consigne, et une phrase dite peut tenter de
faire écrire autre chose au modèle. Le risque est faible, car l'utilisateur
choisit chaque suggestion ; la sortie reste bornée dans tous les cas.

### 5.5 Une demande en cours à la fois

Même règle que `comp`. Une demande qui arrive pendant une autre attend. Une
troisième remplace celle qui attend, et la remplacée reçoit
`{"type":"error","id":…,"reason":"superseded","fatal":false}`.

Le serveur n'annule pas l'appel Mistral en cours : il rend sa réponse. Le
client ignore toute réponse dont l'`id` n'est pas celui de sa dernière
demande.

### 5.6 Erreurs

Toutes non fatales, avec l'`id` de la demande quand il est lisible :

| `reason` | Sens |
|---|---|
| `predict needs an id, number or string` | `id` absent ou mal typé |
| `text must be a string` | `text` absent ou mal typé |
| `invalid dialog` | `dialog` n'est pas une liste de tours valides |
| `too long` | plus de 500 caractères, ou plus de 4 tours |
| `superseded` | demande remplacée (§5.5) |
| `backend unavailable` | Mistral en échec |
| `unreadable answer` | réponse du modèle inexploitable |

Sur une erreur, le client n'affiche rien. La frappe continue.

## 6. Configuration et surveillance

| Clé | Défaut | Rôle |
|---|---|---|
| `pred.model` | `mistral-small-latest` | modèle de prédiction |
| `limits.maxSessions.pred` | `0` | flux `pred` ouverts au plus ; `0` coupe la fonction |

Les deux clés se rechargent sans redémarrage, comme celles de `comp`.

**Piège.** Le fichier de configuration refuse toute clé inconnue. Un
fichier qui porte `pred` empêche donc un binaire plus ancien de démarrer.
Dans l'autre sens, rien à faire : un fichier sans `pred` laisse la fonction
coupée.

`/status/general` gagne, pour `pred`, les mêmes rubriques que les trois
autres fonctions : `sessions.pred`, `backend.pred` et le compteur
`usage.predTokens`, total et par compte. L'unité est celle de la
facturation Mistral.

Le journal ne contient jamais le texte de la bulle ni celui du dialogue.

`pred` passe par le même `TaskPool` que les autres fonctions : ses appels
comptent dans `mistral.workers`.

## 7. Ce que fait le client (recommandé, hors serveur)

1. **Trois moments pour demander.** Une pause de frappe ; juste après une
   suggestion acceptée ; quand l'interlocuteur finit de parler et que la
   bulle est vide.
2. **La pause** : 500 ms sans frappe, valeur de départ à régler à l'essai.
   Elle reste plus courte que celle de `comp` (0,8 s).
3. **Envoyer les 2 derniers tours** dans `dialog`. Un tour se ferme quand
   l'autre personne prend la parole.
4. **Accepter une partie d'une suggestion.** Toucher un mot accepte la
   suggestion jusqu'à ce mot. Sans cela, le gain s'effondre : la suggestion
   entière n'est juste que dans 13 à 17 % des demandes (§4.3).
5. **Ignorer une réponse en retard** : celle dont l'`id` n'est pas le
   dernier envoyé, ou qui arrive après une nouvelle frappe.
6. **Un texte accepté est un texte tapé.** Il suit le même chemin que le
   reste de la bulle, `comp` comprise.
7. **Compter** les suggestions affichées et les suggestions acceptées. Le
   serveur est sans état : il ne peut pas le savoir (§11).
8. **Informer l'utilisateur** que son texte en cours et les paroles de son
   interlocuteur partent chez Mistral AI.

## 8. Implémentation

### 8.1 Ce qui existe et se réutilise

- `MistralChat::Complete` (`mcu/src/speech/mistralchat.cpp`) : une
  complétion de chat qui rend un objet JSON, température 0. Utilisée telle
  quelle.
- `SpeechSession`, `StreamingHandler`, `TokenStore`, `BackendHealth` : déjà
  indexés par fonction (`SpeechFunctionCount`).
- La règle du `Makefile` qui compile `comp_prompt.txt` en chaîne : la même
  pour `pred_prompt.txt`.

### 8.2 Ce qui s'ajoute

| Fichier | Changement |
|---|---|
| `mcu/include/speech/speechfunction.h` | `SpeechFunction::Pred`, nom `pred`, `SpeechFunctionCount` à 4 |
| `mcu/include/speech/predfilter.h`, `mcu/src/speech/predfilter.cpp` | nouveau : `replace` et les garde-fous du §5.4, sans réseau |
| `mcu/include/speech/predsession.h`, `mcu/src/speech/predsession.cpp` | nouveau : la session, sur le modèle de `CompSession` |
| `mcu/src/speech/pred_prompt.txt` | nouveau : la consigne |
| `mcu/src/speech/speechmain.cpp` | la fabrique `SetFactory(SpeechFunction::Pred, …)` |
| `mcu/include/speech/speechconfig.h`, `mcu/src/speech/speechconfig.cpp` | `pred.model`, `limits.maxSessions.pred` à 0 |
| `mcu/include/speech/usage.h`, `mcu/src/speech/usage.cpp` | `predTokens`, `AddPredTokens` |
| `mcu/src/speech/speechstatus.cpp` | `usage.predTokens` dans les deux rendus |
| `mcu/Makefile` | `predfilter.o`, `predsession.o` dans `SPEECHOBJS`, règle du prompt, cible `check-speech-pred` |

### 8.3 Pièges

- `speechfunction.h` est partagé avec le client du mediaserver
  (`mcu/src/speech/speechservice.cpp`, tableau `open[SpeechFunctionCount]`).
  Passer le compte à 4 agrandit ce tableau. Le mediaserver n'ouvre aucun
  flux `pred`. Dans le `/status/general` de speech-server, il ne lit que
  `backend.mistral` : les rubriques `pred` ne le touchent pas.
- `PredSession` reprend de `CompSession` la file « une demande en cours,
  une en attente ». Ce sont une quarantaine de lignes semblables dans deux
  classes. `CompSession` n'est pas modifiée par ce chantier (§12, point 2).
- `MistralChat` borne la réponse à 300 tokens : 4 suites de 5 mots tiennent
  largement.

## 9. Plan

Chaque lot compile et passe `make check`.

| Lot | Contenu | Livrable |
|---|---|---|
| 0 | la sonde | fait (§4) |
| 1 | la fonction : §8.2 en entier, avec une première consigne, et les tests du §10.1 | fait : un `speech-server` qui sert `pred` quand on l'active |
| 2 | la consigne : la retravailler sur le corpus (suites courtes et longues), test de référence du §10.2 | fait : consigne et seuil du test fixés |
| 3 | la livraison : `docs/SPEECH-SERVER.md`, fichier de configuration livré, `README`, version | fait : version 1.20.0 |
| 4 | le client et l'essai réel (§11) | hors de ce dépôt |

## 10. Tests

### 10.1 Dans `make check`, sans réseau

Avec le faux Mistral HTTP (`mcu/tests/fake_mistral_http.h`) :

- `PredFilter` : `replace` sur bulle vide, bulle finie par un blanc, mot en
  cours, caractères hors du plan de base (2 unités UTF-16) ; chacun des sept
  garde-fous du §5.4, avec un cas qui échoue si le garde-fou est retiré ;
- `PredSession` : demande et réponse ; `dialog` absent ; chaque erreur du
  §5.6 ; remplacement de la demande en attente ; réponse du modèle mal
  formée comptée dans `discarded` ; tokens comptés par compte ;
- configuration : `pred.model`, `limits.maxSessions.pred`, défaut à 0, clé
  inconnue sous `pred` refusée ;
- ouverture : 429 tant que la borne vaut 0 ; jeton `pred` refusé sur
  `/streaming/comp` et l'inverse ;
- `/status/general` : les rubriques `pred` dans les deux rendus.

### 10.2 Hors `make check`, contre le vrai Mistral

Un test `DISABLED_SpeechPredReference`, lancé par
`make -C mcu check-speech-pred`, sur le modèle de `check-speech-comp`. Il
joue le corpus (`mcu/tests/fixtures/speech/pred/dialogs.json`) : pour
chaque message de l'utilisateur, bulle vide et 2 tours de dialogue, il
vérifie qu'une suggestion commence par le bon mot.

Le seuil est de 50 %. Trois passes avec la consigne livrée donnent 24, 22
et 22 messages sur 37, soit 59 à 65 %, pour 577 tokens par demande. La
première consigne essayée donnait 20 sur 37 pour 478 tokens. Le test est à
relancer avant tout changement de consigne ou de modèle.

Ce que la consigne livrée ne règle pas :

- les suites courtes (1 ou 2 mots) font 36 à 40 % des suites, pas la
  moitié demandée ;
- le modèle invente parfois un fait personnel malgré la règle. Exemple :
  après « Mon numéro de dossier est le », il propose « 123456 ».

## 11. L'essai réel et le critère d'arrêt

Les mesures du §4 ne disent pas si la fonction sert. Lire des suggestions
prend du temps : un utilisateur qui tape vite peut y perdre.

L'essai se fait avec de vrais utilisateurs, `pred` activée pour eux seuls.
Le client compte les suggestions affichées et les suggestions acceptées
(§7, point 7).

Critère d'arrêt, fixé avant l'essai : si moins d'une demande sur cinq
conduit à une suggestion acceptée après deux semaines d'usage, la fonction
est retirée. Le seuil est à confirmer (§12, point 1).

## 12. Questions ouvertes

1. **Le seuil du critère d'arrêt** (§11) : une sur cinq, deux semaines.
   Proposition, à confirmer avant l'essai.
2. **La file commune à `comp` et `pred`** (§8.3). Deux voies : la recopier
   dans `PredSession`, ou l'extraire dans une classe partagée, ce qui
   modifie `CompSession`. Recommandation : la recopier au lot 1, pour ne
   pas toucher à `comp` ; l'extraire si une troisième fonction en a besoin.
3. **La latence** : 0,8 s en médiane. Acceptable sur une pause, à juger à
   l'essai. Pistes non mesurées : 3 suggestions au lieu de 4, suites plus
   courtes.
4. **Les clients visés.** Sur un téléphone, le clavier prédit déjà le mot
   suivant. `pred` y garde un avantage : elle connaît le dialogue.

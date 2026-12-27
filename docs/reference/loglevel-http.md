# `/status/loglevel` — le journal de débogage à chaud

Ce point HTTP lit et bascule le journal de débogage du mediaserver, sans
redémarrage ni coupure d'appel. Il est servi sur le port de l'API de contrôle
(`[control] port`).

```sh
# Lire
curl http://mediaserver:8080/status/loglevel

# Activer
curl --json '{"debug":true}' http://mediaserver:8080/status/loglevel

# Désactiver
curl --json '{"debug":false}' http://mediaserver:8080/status/loglevel
```

`--json` demande curl 7.82. Avant : `-H 'Content-Type: application/json' -d '…'`.

`GET` et `POST` rendent `200` et l'état courant : `{"debug":true}` ou
`{"debug":false}`.

- Le réglage vaut pour tout le processus, libmedikit comprise.
- Chaque bascule laisse une ligne `[LOG]` dans le journal.
- Le changement **n'est pas enregistré** : au redémarrage, `[log] debug` de
  `mediaserver.toml` reprend la main.
- Le point ne demande **aucune authentification**, comme les autres `/status/*`.
  Le réserver au réseau d'administration.

Une requête refusée ne change rien, et répond `{"error":"…"}` :

| Code | Cause |
|---|---|
| `400` | JSON invalide, champ inconnu, `debug` absent ou non booléen |
| `405` | méthode autre que `GET` ou `POST` |
| `413` | corps de plus de 4096 octets |
| `415` | `Content-Type` autre que `application/json` |

Le journal de débogage est volumineux : le couper après le diagnostic.

Code : `mcu/src/loglevelhandler.cpp`. Tests : `mcu/tests/test_loglevel.cpp`.

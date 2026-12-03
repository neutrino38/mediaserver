# Adresses du serveur lues sur ses interfaces

> Statut : **codé**. Reste la recette sur une machine à deux cartes (§6).
>
> Vocabulaire : celui de [`NETWORK-CONFIGURATION.md`](../../NETWORK-CONFIGURATION.md).
> Un **profil** est une adresse que le serveur lie et annonce : `publicv4`,
> `publicv6`, `internalv4`, `internalv6`. Un **côté** est public ou
> interne.

## 1. Objectif

L'exploitant écrit les adresses du serveur dans `[network]` (`public_ip`,
`internal_ip`). Il les recopie donc depuis la machine. Une adresse qui change
casse le démarrage : nouvelle machine, nouveau bail, clone d'une VM.

Il peut écrire plutôt :

```toml
[network]
public_if = "ens18"
public_family = "both"
internal_if = "ens19"
```

Cela veut dire : « le côté public est l'interface `ens18`, en IPv4 et en
IPv6 ; le côté interne est `ens19`, en IPv4 seulement ». Le serveur lit les
adresses de ces interfaces au démarrage. Il remplit la table des profils
avec elles.

L'adresse écrite à la main reste possible, et elle l'emporte (§3).

## 2. Les clés

| Clé | Valeurs | Défaut | Rôle |
|---|---|---|---|
| `public_if` | nom d'interface (`ens18`) | `""` | le côté public est cette interface |
| `public_family` | `"v4"`, `"v6"`, `"both"` | `"v4"` | familles lues sur `public_if` |
| `internal_if` | nom d'interface | `""` | le côté interne est cette interface |
| `internal_family` | `"v4"`, `"v6"`, `"both"` | `"v4"` | familles lues sur `internal_if` |

La famille par défaut est `"v4"`. Une IPv6 présente sur l'interface ne crée
donc pas un profil que l'exploitant n'a pas demandé.

`"both"` exige les **deux** familles. Sans IPv6 utilisable, le serveur refuse
de démarrer. L'exploitant a demandé l'IPv6 : un serveur qui démarrerait sans
elle ne le révélerait qu'au premier appel IPv6.

`public_family = "v6"` ou `"both"` sans `public_if` est refusé à la lecture
du fichier. `"v4"` seul est accepté : c'est la valeur par défaut, l'écrire ne
change rien. C'est ce qui permet à l'exemple commenté `mediaserver.toml` de
rester valide une fois décommenté.

L'interface se désigne par son **nom**, jamais par son adresse MAC. Un nom
qui change d'une version de système à l'autre (`eth0` → `ens18`) se fige
dans la configuration réseau (systemd-networkd, udev), pas dans le
mediaserver.

## 3. L'adresse écrite à la main l'emporte, famille par famille

Exemple :

```toml
public_ip = ["203.0.113.6"]
public_if = "ens18"
public_family = "both"
```

`publicv4` vaut `203.0.113.6`. `publicv6` est lue sur `ens18`.

`public_ip` garde toutes ses règles. Elle n'a pas à être portée par
l'interface : elle peut être l'adresse vue de l'extérieur d'un NAT.

C'est aussi la réponse au cas « plusieurs adresses sur l'interface » (§4.3).
Désigner l'adresse v4 à la main ne fait pas perdre la v6 lue sur
l'interface.

## 4. Choisir l'adresse d'une interface

### 4.1 L'interface

Le serveur refuse de démarrer si l'interface n'existe pas, ou si elle n'est
pas up. « Up » veut dire `IFF_UP` et `IFF_RUNNING` : l'interface est activée
et a sa porteuse. C'est l'état `UP` qu'affiche `ip link`.

### 4.2 Quelles adresses comptent

| Adresse | Côté public | Côté interne | Pourquoi |
|---|---|---|---|
| loopback, link-local (`169.254/16`, `fe80::/10`), multicast | écartée | écartée | joignable de nulle part ailleurs (`IPAddress::IsAnnounceable`) |
| v4 privée (`10/8`, `172.16/12`, `192.168/16`) | gardée | gardée | le cas nominal du NAT, côté public |
| v4 publique | gardée | **refusée** | même règle que `internal_ip` (`AddressProfiles::AddInternal`) |
| v6 ULA (`fc00::/7`) | écartée | gardée | une ULA ne se route pas sur Internet |
| v6 **temporaire** (RFC 8981) | écartée | écartée | elle change toutes les quelques heures, alors que la table est figée |
| v6 **dépréciée**, **tentative** ou en échec de DAD | écartée | écartée | le noyau ne l'emploie déjà plus, ou pas encore |

« Écartée » veut dire qu'elle ne compte pas. « Refusée » veut dire que le
serveur ne démarre pas : une IPv4 publique sur l'interface interne est
presque à coup sûr une erreur de câblage ou d'interface.

**Piège 1** : `getifaddrs` ne dit pas si une adresse IPv6 est temporaire,
dépréciée ou tentative. Le serveur lit donc les adresses par netlink
(`RTM_GETADDR`). Les drapeaux sont dans l'attribut `IFA_FLAGS` (32 bits),
ou à défaut dans `ifa_flags` (8 bits).

**Piège 2** : `IFA_F_TEMPORARY` a la même valeur que `IFA_F_SECONDARY`. Sur
une IPv4, ce drapeau marque un simple alias. Le serveur ne lit donc ces
drapeaux que sur une IPv6.

### 4.3 Une seule adresse : elle est prise

C'est le cas courant. Le journal dit d'où elle vient :

```
-Profile publicv6: 2001:db8::5 (interface ens18, auto)
```

### 4.4 Plusieurs adresses de la même famille : refus

Exemple : `ens18` porte `203.0.113.5` et `203.0.113.6`. Le serveur refuse de
démarrer, et liste les candidates :

```
-MCU cannot start: network.public_if: interface ens18 has 2 usable IPv4 addresses (203.0.113.5, 203.0.113.6): choose one with public_ip
```

Pourquoi ne pas prendre l'adresse « primaire » : l'ordre des adresses suit
l'ordre de leur configuration. Une deuxième adresse ajoutée pour un autre
service pourrait prendre la place sans bruit. Une mauvaise adresse dans le
SDP ne se voit qu'au premier appel, qui reste muet. Le refus ne coûte qu'une
fois, au premier démarrage.

La règle s'applique par famille.

### 4.5 Aucune adresse retenue : refus

Le message liste les adresses vues, et pourquoi chacune est écartée :

```
-MCU cannot start: network.public_if: interface ens18 has no usable IPv6 address (seen: fe80::1%ens18 loopback, link-local or multicast; 2001:db8::9 temporary)
```

Une interface qui n'a pas encore son adresse au démarrage (DHCP, SLAAC
lents) est un problème d'ordre de démarrage. L'unité systemd attend
`network-online.target`. Cela ne suffit que si le service réseau le signale
vraiment (`systemd-networkd-wait-online`, `NetworkManager-wait-online`). Le
serveur n'attend pas lui-même : une attente bornée retarderait seulement le
même refus.

**Piège 3** : ces refus sortent avec le code 255, comme les autres erreurs
d'adressage. L'unité ne bloque les relances que sur le code 78. systemd
relance donc le serveur en boucle tant que l'interface manque.

### 4.6 Ce qui ne change pas

- L'adresse **annoncée** reste celle de bind, sauf `publicv4` derrière `nat`.
- `nat = "auto"` accepte une adresse privée lue sur `public_if`, comme une
  adresse écrite dans `public_ip`.
- La table reste **figée** au démarrage. Une adresse qui change ensuite
  impose un redémarrage. Suivre les changements par netlink (`RTM_NEWADDR`)
  n'est pas prévu : les appels en cours garderaient l'ancienne adresse dans
  leur SDP. La table figée garantit qu'un appel est annoncé de la même façon
  du début à la fin.
- Un `internal_if` restreint l'API de contrôle à l'adresse interne lue,
  comme `internal_ip`. Le serveur XML-RPC lit la table des profils, pas la
  configuration.

## 5. Construction

- `InterfaceAddresses::Select` (`mcu/src/interfaceaddresses.cpp`) est une
  fonction pure. Elle reçoit les interfaces (nom, état, adresses et
  drapeaux), un nom, une famille et un côté. Elle rend l'adresse, ou l'erreur
  à afficher.
- `InterfaceAddresses::ReadAll` remplit cette liste par netlink
  (`RTM_GETLINK`, puis `RTM_GETADDR`).
- `main()` passe le résultat à `AddressProfiles::AddPublic` ou `AddInternal`,
  qui gardent leurs contrôles. Il saute une famille déjà remplie par
  `public_ip` ou `internal_ip`.

Tests (`mcu/tests/test_interface_addresses.cpp`) : `Select` sur des
interfaces écrites à la main, et `ReadAll` comparée à `getifaddrs` sur la
machine de test.

## 6. Ce que le serveur publie

`/status/general` et `GetNetworkProfiles` (API `/mcu` et `/jsr309`) donnent,
pour chaque profil :

- `source` : `"manual"` (`public_ip`, `internal_ip`), `"interface"`
  (`public_if`, `internal_if`) ou `"hostname"` (rien n'est configuré). `""`
  pour un profil indisponible ;
- `interface` : le nom de l'interface lue, `""` hors `"interface"`.

L'exploitant vérifie ainsi ce que le serveur a retenu, sans lire le journal.
Les deux champs s'ajoutent aux autres, qui ne changent pas : un contrôleur
écrit pour une version précédente les ignore.

`GetNetworkProfiles` n'a pas d'équivalent dans les schémas MOTELI v2
d'elixip (`moteli_mcu.proto`, `moteli_jsr309.proto`). Il n'y a donc aucun
message à mettre à jour.

Recette non faite : démarrage sur une machine à deux cartes, IPv4 et IPv6.

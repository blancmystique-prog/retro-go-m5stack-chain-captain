# Retro-Go pour M5Stack Chain Captain (SKU C160)

Portage de [ducalex/retro-go](https://github.com/ducalex/retro-go) sur le **M5Stack Chain Captain (SKU C160)**, une console de poche ESP32-S3R8 avec un écran 1,54 po 240 × 240, utilisée avec le **M5Stack Chain Joystick (U205)**. Émulateurs inclus : NES, SNES, Game Boy, Game Boy Color, Master System, Game Gear, ColecoVision, PC Engine, Atari Lynx, Game & Watch et Doom.

Le Chain Captain n'a **pas de fente microSD**. Les ROMs sont stockées dans une partition FAT `vfs` de 12 Mo dans la flash interne de 16 Mo. On les téléverse par Wi-Fi grâce au serveur de fichiers intégré de Retro-Go, que la console offre depuis son propre point d'accès Wi-Fi.

> Portage par **Olivier Gauthier / le Labo**. Basé sur retro-go de ducalex et ses contributeurs. Sous licence **GPLv2**, comme le projet d'origine (voir [COPYING](COPYING) et le [README d'origine](README.retro-go.md)).

**Versions :**

| Version | État |
| --- | --- |
| [v1.0.0](https://github.com/blancmystique-prog/retro-go-m5stack-chain-captain/releases/tag/v1.0.0) | Version stable publiée. |
| [v1.0.1-rc1](https://github.com/blancmystique-prog/retro-go-m5stack-chain-captain/releases/tag/v1.0.1-rc1) | **Pré-version de diagnostic, pas encore testée sur le matériel.** Corrige un écran noir probable au démarrage à froid (voir [Dépannage](#dépannage)). |
| v1.1.0 | Prévue (voir [Feuille de route](#feuille-de-route)). |

## Matériel requis

- **M5Stack Chain Captain, SKU C160** (ESP32-S3R8, 16 Mo de flash, 8 Mo de PSRAM octale, écran LCD JD9853A 240 × 240, codec audio ES8311)
- **M5Stack Chain Joystick, SKU U205**, branché sur le port `PORT.CHAIN` du Captain avec le connecteur Chain Bridge fourni. Côté joystick, utilise son port **`IN`**.
- Facultatif : **M5Stack Chain Angle, SKU U208**, branché en série n'importe où sur la chaîne. Il sert de bouton de volume.
- Un câble USB-C **de données** (un câble de charge seulement ne suffit pas pour flasher).

## Schéma de branchement

```mermaid
flowchart LR
    subgraph CAPTAIN["M5Stack Chain Captain (C160)"]
        ESP["ESP32-S3R8"]
        PM1["M5PM1<br/>0x6E<br/>gestion d'alimentation"]
        IOE["M5IOE1<br/>0x4F<br/>extension d'E/S"]
        LCD["Écran JD9853A<br/>240 × 240"]
        AUD["Codec ES8311 (0x18)<br/>+ ampli AW8737A (GPIO21)"]
        BTN["Bouton d'alimentation rouge"]
        CHAIN["PORT.CHAIN<br/>UART1 : TX GPIO18, RX GPIO17"]
    end
    JOY["Chain Joystick (U205)<br/>port IN"]
    ANG["Chain Angle (U208)<br/>facultatif, volume"]

    ESP -- "I2C interne<br/>SDA GPIO3, SCL GPIO2<br/>100 kHz" --- PM1
    ESP -- "I2C interne" --- IOE
    ESP -- "I2C interne" --- AUD
    ESP -- "SPI : MOSI GPIO16, CLK GPIO15,<br/>CS GPIO45, DC GPIO46" --> LCD
    BTN --- PM1
    PM1 -- "G3 (PMG3_CHAIN5V_EN)<br/>active le 5 V" --> CHAIN
    IOE -- "PYG4 : boost 5 V" --> CHAIN
    IOE -- "PYG12 : alimentation<br/>PYG1 : reset<br/>PYG11 : rétroéclairage (PWM)" --> LCD
    IOE -- "PYG5 : alimentation du codec" --> AUD
    CHAIN -- "Chain Bridge" --> JOY
    JOY -. "chaînage" .-> ANG
```

| Élément | Bus / adresse | Broches et rôle |
| --- | --- | --- |
| Bus I2C interne | 100 kHz | **SDA = GPIO3**, **SCL = GPIO2** de l'ESP32-S3 |
| M5PM1 (gestion d'alimentation) | I2C `0x6E` | Sa broche **G3** (`PMG3_CHAIN5V_EN`), en sortie push-pull, active le 5 V de `PORT.CHAIN`. Lit aussi la batterie. Gère le bouton rouge. |
| M5IOE1 (extension d'E/S) | I2C `0x4F` | **PYG12** : alimentation de l'écran. **PYG1** : reset de l'écran. **PYG11** : rétroéclairage (PWM). **PYG4** : boost 5 V (SY7088) pour les ports. **PYG5** : alimentation du codec audio. **PYG3** : état de charge. |
| Écran JD9853A 240 × 240 | SPI | MOSI GPIO16, CLK GPIO15, CS GPIO45, DC GPIO46. Reset et rétroéclairage passent par la M5IOE1. |
| Codec ES8311 | I2C `0x18` | I2S : MCLK GPIO40, BCK GPIO38, WS GPIO41, DATA GPIO42 |
| Ampli haut-parleur AW8737A | GPIO | GPIO21 |
| Boutons | GPIO | KEYA (OK) GPIO1, KEYB (PREV) GPIO4, KEYC (NEXT) GPIO5 |
| PORT.CHAIN | UART1, 115200 bauds | TX GPIO18, RX GPIO17. 5 V activé au démarrage par la M5PM1 (G3) et la M5IOE1 (PYG4). |

À ne pas confondre : le « GPIO3 » qui active le 5 V du port Chain est la broche **G3 de la M5PM1**, pas le GPIO3 de l'ESP32-S3 (qui est le SDA du bus I2C).

Le firmware détecte les modules Chain tout seul et refait un balayage environ toutes les 2 secondes tant qu'aucun joystick n'est trouvé : on peut donc le brancher à chaud. Le joystick et le capteur d'angle peuvent être dans n'importe quel ordre. Sens du connecteur Chain Bridge : la flèche triangulaire pointe vers l'extérieur du Captain (voir la doc M5Stack).

## Installation

Il y a deux façons de flasher. Dans les deux cas, mets d'abord le Captain en **mode téléchargement** : branche-le en USB-C, puis **tiens le bouton rouge enfoncé jusqu'à ce que la LED verte sur le côté clignote**.

Installe esptool une seule fois si ce n'est pas déjà fait (`pip3 install esptool`). Les commandes ci-dessous utilisent la syntaxe d'esptool v5. Remplace `/dev/cu.usbmodemXXXX` par ton port (`ls /dev/cu.usbmodem*` sur macOS, `/dev/ttyACM*` sur Linux, `COMx` sur Windows).

### a) Image complète (v1.0.0) : première installation

Télécharge `retro-go-m5stack-chain-captain.img` depuis la [release v1.0.0](https://github.com/blancmystique-prog/retro-go-m5stack-chain-captain/releases/tag/v1.0.0).

```bash
cd ~/Downloads
curl -fLO https://github.com/blancmystique-prog/retro-go-m5stack-chain-captain/releases/download/v1.0.0/retro-go-m5stack-chain-captain.img
shasum -a 256 retro-go-m5stack-chain-captain.img
esptool --chip esp32s3 --port /dev/cu.usbmodemXXXX --baud 460800 write-flash 0x0 retro-go-m5stack-chain-captain.img
```

- L'image fait 15 597 824 octets. SHA-256 attendu : `e3fa373073b094f320efcb499ed343138cbca6a97b6ceea4589aa0b901b76c50`.
- Elle s'écrit à l'offset `0x0` et contient le bootloader, la table de partitions, le launcher, retro-core, prboom-go et une partition `vfs` vide. **Elle efface les ROMs déjà présentes sur la console.**

### b) Mise à jour des applications seulement (garde les ROMs)

Pour mettre à jour sans perdre les jeux, on écrit seulement les trois applications :

| Fichier | Offset | Partition |
| --- | --- | --- |
| `launcher.bin` | `0x10000` | launcher |
| `retro-core.bin` | `0x110000` | retro-core |
| `prboom-go.bin` | `0x210000` | prboom-go |
| (non touché) | `0x2e0000` | `vfs` : ROMs, sauvegardes, config |

**Pré-version v1.0.1-rc1** (diagnostic, **pas encore testée sur le matériel**) : elle attend jusqu'à 2 s que la M5IOE1 réponde au démarrage, avec un signal de réveil comme le pilote officiel M5Stack. Elle est basée sur la v1.0.0 et utilise la même table de partitions.

```bash
cd ~/Downloads && curl -fLO https://github.com/blancmystique-prog/retro-go-m5stack-chain-captain/releases/download/v1.0.1-rc1/chain-captain-v1.0.1-rc1-apps.zip && unzip -o chain-captain-v1.0.1-rc1-apps.zip && cd chain-captain-v1.0.1-rc1-apps && shasum -a 256 -c SHA256SUMS && esptool --chip esp32s3 --port /dev/cu.usbmodemXXXX write-flash 0x10000 launcher.bin 0x110000 retro-core.bin 0x210000 prboom-go.bin
```

`shasum -a 256 -c SHA256SUMS` doit afficher `OK` pour les trois fichiers.

## Téléverser les ROMs par Wi-Fi (point d'accès)

Au premier démarrage, la partition `vfs` est formatée au besoin. Le firmware crée les dossiers `/roms/` et écrit la config Wi-Fi par défaut dans `/retro-go/config/wifi.json` (seulement si le fichier n'existe pas encore) :

```json
{
  "ssid0": "RetroGo-Captain",
  "password0": "retrogo123",
  "mode0": 1
}
```

`mode0: 1` veut dire que l'emplacement 0 est un **point d'accès**. Le Wi-Fi est **désactivé par défaut** : il faut l'allumer depuis le menu. Les menus de Retro-Go sont en anglais.

1. Dans le launcher, appuie sur **KEYC + KEYA** pour ouvrir **Options**.
2. Va dans **Wi-Fi options**, puis **Manage networks**, puis **Slot 0**, puis **Connect**. La console démarre le point d'accès **`RetroGo-Captain`** (mot de passe WPA2 **`retrogo123`**).
   - **Wi-Fi options**, puis **Wi-Fi enable**, ne marche que si un emplacement a déjà été choisi (ligne **Wi-Fi profile**). Sinon, passe par **Slot 0**, puis **Connect**.
3. Sur ton ordinateur ou ton téléphone, connecte-toi au réseau Wi-Fi `RetroGo-Captain`.
4. Ouvre **http://192.168.4.1/** dans un navigateur. C'est le serveur de fichiers de Retro-Go, activé par défaut dans le launcher. S'il est éteint, active-le dans **Options**, puis **File server**.
5. Téléverse tes ROMs dans le dossier `/roms/<système>` correspondant, puis reviens au launcher pour voir la liste.

Autres notes :
- **Options**, puis **Wi-Fi options**, puis **Wi-Fi access point** est le raccourci d'origine de Retro-Go. Il démarre toujours un point d'accès **`retro-go`** / **`retro-go`**, aussi à http://192.168.4.1/.
- Pour utiliser ton Wi-Fi maison, modifie `/retro-go/config/wifi.json` avec le gestionnaire de fichiers (`mode0` à `0` pour le mode client), ou passe par **Wi-Fi options**, puis **Manage networks**.
- Une fois le Wi-Fi activé, il reste activé au prochain démarrage.

## Contrôles

### Bouton d'alimentation rouge et LED

Le bouton rouge est géré par la puce M5PM1, pas par le firmware.

| Action | Effet |
| --- | --- |
| **Un clic court** | Allume la console |
| **Double-clic** | Éteint la console |
| **Tenir enfoncé** jusqu'à ce que la LED verte clignote | Mode téléchargement (pour flasher) |

| LED | Signification |
| --- | --- |
| LED **rouge** | Charge |
| LED **verte** | Console en marche (elle clignote en mode téléchargement) |

### Boutons de jeu

| Touche Retro-Go | Contrôle physique |
| --- | --- |
| Haut / Bas / Gauche / Droite | Chain Joystick (zone morte de ±45 sur les axes int8) |
| **Select** | Clic du Chain Joystick (appuyer sur le manche) |
| **A** | **KEYA** (OK), GPIO1 |
| **B** | **KEYB** (PREV), GPIO4 |
| **Start** | **KEYC** (NEXT), GPIO5 |
| Volume (facultatif) | Molette du Chain Angle (U208) |

### Combos

| Combo | Action |
| --- | --- |
| **KEYC (Start) + clic du joystick (Select)** | En jeu : ouvre le menu de jeu Retro-Go (sauvegarder/charger un état, redémarrer, quitter). Dans le launcher : ouvre le menu À propos. |
| **KEYC (Start) + KEYA (A)** | Ouvre le menu **Options** (volume, luminosité, mise à l'échelle, Wi-Fi, serveur de fichiers, etc.) |
| Tenir **KEYA (A)** au démarrage | Mode de récupération |

Les combos ne se déclenchent que si exactement ces touches sont enfoncées.

Dans la v1.0.0 et la v1.0.1-rc1, il n'y a pas d'option « Éteindre » dans les menus : on éteint avec le double-clic sur le bouton rouge.

## Systèmes supportés

L'image est construite avec `launcher`, `retro-core` et `prboom-go` (voir `components/retro-go/targets/m5stack-chain-captain/env.py`).

| Système | Dossier sur la console | Extensions |
| --- | --- | --- |
| Nintendo Entertainment System | `/roms/nes` | `nes fc fds nsf zip` |
| Super Nintendo (peut ralentir) | `/roms/snes` | `smc sfc zip` |
| Game Boy | `/roms/gb` | `gb gbc zip` |
| Game Boy Color | `/roms/gbc` | `gbc gb zip` |
| Sega Master System | `/roms/sms` | `sms sg zip` |
| Sega Game Gear | `/roms/gg` | `gg zip` |
| ColecoVision (BIOS inclus dans le firmware) | `/roms/col` | `col rom zip` |
| PC Engine | `/roms/pce` | `pce zip` |
| Atari Lynx | `/roms/lnx` | `lnx zip` |
| Game & Watch | `/roms/gw` | `gw` |
| Doom | `/roms/doom` | `wad zip` |

**Non supportés dans ce portage :** Game Boy Advance, Mega Drive / Genesis, Atari 2600 et MSX. Le launcher d'origine connaît ces systèmes, mais leurs émulateurs ne sont pas inclus dans cette image.

L'espace total pour les ROMs, les sauvegardes et la config est d'environ 12 Mo. Les fichiers `.zip` sont acceptés pour la plupart des systèmes.

**Aucune ROM n'est fournie.** Utilise des jeux dont tu possèdes légalement une copie, ou des homebrews.

## Feuille de route

- **v1.0.1** : correctif du réveil de la M5IOE1 au démarrage à froid, en test dans la pré-version v1.0.1-rc1.
- **v1.1.0** (prévue, après un test matériel) : une option **« Éteindre »** dans les menus, et une **extinction automatique après inactivité** (10 min dans le launcher, 15 min en jeu). Pensée pour que les enfants puissent gérer la console seuls.

## Dépannage

**Le son joue (et la petite musique), mais l'écran reste noir.**
Cause probable : au démarrage à froid, la M5IOE1, qui alimente l'écran, répond plusieurs centaines de millisecondes après l'ESP32, et la v1.0.0 lui parlait trop tôt. Essaie la pré-version [v1.0.1-rc1](https://github.com/blancmystique-prog/retro-go-m5stack-chain-captain/releases/tag/v1.0.1-rc1) (mise à jour des applications seulement, les jeux restent). Pour vérifier, fais un vrai démarrage à froid : débranche l'USB, éteins avec un double-clic, attends 10 s, rallume sur batterie avec un clic court. Capture ensuite le log série et cherche `M5IOE1` :

```bash
python3 - <<'EOF'
import serial, time, glob, os
out = open(os.path.expanduser("~/Desktop/captain.log"), "wb")
end = time.time() + 30
print("Branche le Captain maintenant (30 s)...")
while time.time() < end:
    ports = glob.glob("/dev/cu.usbmodem*")
    if not ports:
        time.sleep(0.2); continue
    try:
        with serial.Serial(ports[0], 115200, timeout=0.5) as s:
            while time.time() < end:
                out.write(s.read(s.in_waiting or 1)); out.flush()
    except Exception:
        time.sleep(0.2)
out.close(); print("Fini.")
EOF
grep -a "M5IOE1" ~/Desktop/captain.log
```

(Il faut `pyserial` : `python3 -m pip install --user pyserial`.)

- `M5IOE1 OK at 0x4F ...` : la puce répond.
- `M5IOE1 ABSENT after wake ...` : aucune réponse. Débranche tout accessoire des ports Chain, Grove et Ext, recharge la batterie et réessaie.

**La console ne démarre pas et la LED verte clignote.**
Elle est probablement restée en mode téléchargement, par exemple après avoir tenu le bouton rouge trop longtemps. Débranche l'USB, attends quelques secondes, puis rallume normalement.

**Le Mac ne voit pas la console pour flasher.**
Vérifie que le câble USB-C est un câble de données, et mets la console en mode téléchargement (bouton rouge tenu jusqu'à ce que la LED verte clignote).

**Le joystick ne répond pas.**
Vérifie le branchement sur `PORT.CHAIN` et le port `IN` du joystick. Le firmware refait un balayage environ toutes les 2 s.

**Retour au firmware d'usine M5Stack.**
On peut toujours reflasher le firmware d'usine avec M5Burner.

## Compiler depuis les sources

Il faut ESP-IDF (le projet d'origine supporte 4.4 à 5.3 ; ce portage a été compilé avec **ESP-IDF v5.3.2**). Voir [BUILDING.md](BUILDING.md).

```bash
git clone https://github.com/blancmystique-prog/retro-go-m5stack-chain-captain.git
cd retro-go-m5stack-chain-captain
. $IDF_PATH/export.sh

# Compiler toutes les applications et assembler une image avec une partition FAT de 12 Mo
python rg_tool.py --target m5stack-chain-captain --fatsize 12M build-img
# -> retro-go_<version>_m5stack-chain-captain.img

# Ou compiler et flasher directement
python rg_tool.py --target m5stack-chain-captain --fatsize 12M --port /dev/cu.usbmodemXXXX install
```

On peut aussi compiler une seule application avec `idf.py`, par exemple `cd launcher && idf.py -DRG_BUILD_TARGET=RG_TARGET_M5STACK_CHAIN_CAPTAIN build`. L'assemblage de l'image multi-applications passe quand même par `rg_tool.py`.

## Modifications du portage

- Nouvelle cible `components/retro-go/targets/m5stack-chain-captain/` :
  - `config.h` : broches, initialisation du JD9853A, boutons et combos
  - `chain_captain_hw.c/.h` : alimentations M5PM1/M5IOE1, rétroéclairage, audio ES8311/AW8737A, batterie, premier démarrage (stockage et config du point d'accès), protocole UART M5Chain, extinction
  - `env.py`, `sdkconfig`
- Petits ajouts protégés par `RG_TARGET_M5STACK_CHAIN_CAPTAIN` dans `components/retro-go/` : `CMakeLists.txt`, `config.h`, `drivers/audio/i2s.c` (MCLK I2S et activation du codec), `drivers/display/ili9341.h` (rétroéclairage par la M5IOE1), `rg_display.c` (mise à l'échelle FULL par défaut), `rg_i2c.c` (I2C à 100 kHz), `rg_input.c` (touches Chain, batterie), `rg_system.c` (initialisation de la carte, premier démarrage, extinction).

## Crédits et licence

- Portage : **Olivier Gauthier / le Labo**
- Projet d'origine : [ducalex/retro-go](https://github.com/ducalex/retro-go), ses cœurs d'émulation et ses contributeurs
- Références matérielles : documentation et bibliothèques M5Stack pour le Chain Captain, la M5PM1, la M5IOE1 et M5Chain

Sous licence **GNU General Public License v2.0**, comme retro-go d'origine. Voir [COPYING](COPYING). Les notes de licence du projet d'origine s'appliquent aussi : l'émulateur Lynx (handy) est sous licence zlib.

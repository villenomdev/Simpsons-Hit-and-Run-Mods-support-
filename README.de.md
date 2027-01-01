[English](README.md) | [Português](README.pt-BR.md) | [Español](README.es.md) | [Italiano](README.it.md) | [Deutsch](README.de.md) | [简体中文](README.zh-CN.md) | [العربية](README.ar.md)

# The Simpsons: Hit & Run — Android Mod Support 🍩

Eine Android-Portierung von *The Simpsons: Hit & Run* mit nativer Unterstützung für PC-Mods.

Springfield ist geöffnet: Installiere das universelle APK, bring deine eigene Kopie des PC-Spiels mit, lege einen Mod in den Ordner `mods` und wähle ihn im Spiel aus. Kein Desktop-Launcher, keine injizierte DLL und kein Herumstöbern in `Android/data` erforderlich.


Veröffentlicht wird nur das **universelle APK**. Es enthält sowohl `arm64-v8a`- als auch `armeabi-v7a`-Bibliotheken, sodass derselbe Download auf modernen 64-Bit-Handys und älteren 32-Bit-Geräten funktioniert.

## Was diese Portierung leistet

PC-Mods wurden für Windows entwickelt und in vielen Fällen für Funktionen, die Lucas' Mod Launcher bereitstellt. Dieses Projekt implementiert die wichtigen Teile dieser Umgebung direkt in der Android-Engine, statt zu versuchen, Windows-Code auf einem Handy auszuführen.

Zu den Highlights gehören:

- **Mod-Ordner und `.lmlm`-Archive** — lege eines von beiden in den Ordner `mods`.
- **CustomFiles-Unterstützung** — Überschreibungen durch lose Dateien, Pfadumleitungen, `AdditionalFiles` und eine Suche nach Dateien ohne Berücksichtigung der Groß-/Kleinschreibung über den originalen `.rcf`-Archiven.
- **Lua-Unterstützung** — `CustomFiles.lua`, Mod-Einstellungen, PathHandlers, generierte Dateien und das von unterstützten Mods verwendete Scripting.
- **CustomText** — Missionstitel, Briefings, Ziele, Popups und Fehlermeldungen stammen aus dem Mod, statt dass sich Vanilla-Text nach Springfield einschleicht.
- **Benutzerdefiniertes Audio und Dialoge** — Mod-Stimmen, Autogeräusche, Musik und Ogg-Vorbis-Dateien werden aus dem Mod geladen.
- **Benutzerdefinierte Geschäfte und Innenräume** — Mod-Verkäufer, Gespräche in Geschäften, Zentren von Innenräumen, Aufforderungen zum Verlassen und wiederhergestellte Steuerung des Spielers nach dem Betreten eines Innenraums.
- **3D-Vorschauen in der Telefonzelle** — Mod-Autos erscheinen als richtige 3D-Seitenprofile auf dem Podest statt als leere schwarze Hüllen.
- **Benutzerdefinierte Limits** — unterstützte Limits wie der Fahrzeugpool können vom Mod erhöht werden; lange Missionen sind nicht mehr auf die alte Obergrenze von 25 Abschnitten beschränkt.
- **Missionsscripting** — zusätzliche Ziele, Bedingungen, Checkpoints, Trigger und andere von PC-Mods verwendete Befehle.
- **Menüunterstützung** — Mod-Frontends, statische Hintergründe für die Menükamera und `NoMainMenuCameraAnimations` werden von der Engine behandelt.
- **Rendering-Korrekturen** — Umgebungsreflexionen auf Autolack und Materialfarben, die in dunklen Szenen korrekt bleiben. Bürgermeister Quimby ist wieder gelb, wie die Natur es vorgesehen hat.
- **Safe Frontend** — wenn ein Mod-Menü Probleme macht, kann das Spiel das vollständige Originalmenü verwenden und dabei den Rest des Mods aktiv lassen.
- **Diagnostisches gamelog** — ausführliche Protokolle, um fehlende Dateien, unbekannte Script-Befehle, Missionsabschnitte, Abstürze und andere Mod-Probleme aufzuspüren.

Dies ist immer noch eine experimentelle Portierung. Sie wird mit echten Mods auf echter Hardware getestet, aber jeder Mod ist sein eigener kleiner Verkehrsunfall, der nur darauf wartet zu passieren.

## Bevor du anfängst

Du brauchst:

1. Das universelle APK aus dem neuesten Release.
2. Deine eigene Kopie der PC-Version von *The Simpsons: Hit & Run*.
3. Einen Mod-Ordner oder eine `.lmlm`-Datei, wenn du mit Mods spielen möchtest.

In diesem Repository oder im APK sind keine Spiel-Assets enthalten. Du musst die Dateien aus deiner eigenen Kopie des Spiels bereitstellen.

## Installation

### 1. Das APK installieren

Lade das universelle APK unter **Releases** herunter und installiere es auf deinem Android-Gerät.

### 2. Das Spiel einmal starten

Öffne das Spiel und gewähre die Speicherberechtigung, die es anfordert.

### Warum du `Android/data` nicht anfassen musst

Bei neueren Android-Versionen ist der private Ordner jeder App unter `Android/data/` abgeriegelt: Dateimanager können dort nicht frei durch den Ordner einer anderen App stöbern oder Dateien hinein kopieren, was die Installation von Spieldateien und Mods mühsam macht. Diese Portierung meidet diesen Ordner vollständig.

Stattdessen fordert sie die Berechtigung **Zugriff auf alle Dateien** (`MANAGE_EXTERNAL_STORAGE`) an. Ist diese Berechtigung gewährt, liest und schreibt das Spiel in einem normalen, sichtbaren Ordner im gemeinsamen internen Speicher, `Internal storage/Simpsons Hit and Run/`, den jeder Dateimanager öffnen kann. Die Spieldateien, Mods, Konfiguration, Spielstände und `gamelog.txt` liegen alle dort, sodass du sie kopieren, ersetzen und sichern kannst wie jeden anderen Ordner auf dem Handy. Kein Root, kein Computer und kein Graben in eingeschränkten `Android/data`-Ordnern nötig.

Wenn du die Berechtigung verweigerst, kann das Spiel diesen Ordner nicht erreichen. Gewähre sie also, bevor du deine Spieldateien kopierst.

Das Spiel erstellt diese Struktur:

```text
/storage/emulated/0/Simpsons Hit and Run/
├── files/                    <- original PC game files
├── mods/                     <- mod folders and .lmlm files
└── Simpsons_configuration/
    └── Simpsons_configuration.txt
```

In den meisten Dateimanagern wird `/storage/emulated/0/` einfach als **Interner Speicher** angezeigt, also suche nach:

```text
Internal storage/Simpsons Hit and Run/
```

### 3. Die Originaldateien des Spiels kopieren

Kopiere die Assets aus deiner PC-Kopie nach:

```text
/storage/emulated/0/Simpsons Hit and Run/files/
```

Dazu gehören die `.rcf`-Archive und Ordner wie `movies/`, zum Beispiel:

```text
files/
├── art.rcf
├── dialog.rcf
├── missions.rcf
├── music.rcf
├── scripts.rcf
├── sound.rcf
└── movies/
```

Der genaue Dateisatz kann je nach Release und Sprache abweichen. Kopiere die Spieldaten so, wie sie aus deiner PC-Installation stammen.

### 4. Einen Mod hinzufügen

Lege einen Mod-Ordner oder eine `.lmlm`-Datei in:

```text
/storage/emulated/0/Simpsons Hit and Run/mods/
```

Beispiele:

```text
mods/
├── Cops in Springfield/
│   ├── Meta.ini
│   └── CustomFiles/
└── Some Law Enforcement Mod.lmlm
```

Verstecke den Mod nicht in zusätzlichen Ordnern. Bei einem entpackten Mod sollten seine `Meta.ini` und `CustomFiles` direkt im eigenen Ordner des Mods liegen.

### 5. Den Mod im Spiel auswählen

1. Starte das Spiel.
2. Öffne **Options → Mods**.
3. Wähle den Mod aus, den du spielen möchtest.
4. Schließe das Spiel und öffne es erneut.

Der Neustart ist wichtig. Mods ersetzen Menüs, Scripts, Missionen, Sounds und andere Daten, während das Spiel lädt, sodass der ausgewählte Mod einen frischen Start braucht, um vollständig geladen zu werden.

Einen Mod in den Ordner `mods` zu legen, aktiviert ihn nicht von selbst. Wähle **None / Vanilla** unter **Options → Mods** und starte neu, wenn du wieder das Originalspiel möchtest. Vanilla bedeutet wirklich Vanilla: Es werden keine Dateien aus den Mod-Ordnern verwendet.

## Safe Frontend

Manche Mods ersetzen das gesamte Hauptmenü. Wenn ein Mod-Menü defekt oder leer ist oder abstürzt, bevor du die Optionen erreichen kannst, aktiviere Safe Frontend.

Öffne:

```text
/storage/emulated/0/Simpsons Hit and Run/Simpsons_configuration/Simpsons_configuration.txt
```

Setze:

```ini
safe_frontend=true
```

Starte das Spiel dann neu.

Bei aktiviertem Safe Frontend wird das Originalmenü als zusammenhängendes Ganzes verwendet, während das Gameplay des ausgewählten Mods aktiv bleibt. Da der vollständige Asset-Baum des Menüs umgangen wird, werden auch Menü- und HUD-Anpassungen umgangen, die über diese Assets bereitgestellt werden.

Setze es wieder auf `false` und starte neu, um wieder das eigene Menü des Mods zu verwenden.

## Fehlerbehebung

### Das Spiel kann die Originaldateien nicht finden

Prüfe, ob die `.rcf`-Dateien direkt in folgendem Ordner liegen:

```text
/storage/emulated/0/Simpsons Hit and Run/files/
```

Sie sollten nicht in einem weiteren verschachtelten `files`-Ordner liegen.

### Der Mod erscheint nicht unter Options → Mods

Prüfe, ob der Mod-Ordner oder die `.lmlm`-Datei direkt in folgendem Ordner liegt:

```text
/storage/emulated/0/Simpsons Hit and Run/mods/
```

Öffne bei einem entpackten Mod seinen Ordner und stelle sicher, dass `Meta.ini` dort liegt. Wenn du darin einen weiteren Ordner mit demselben Mod-Namen siehst, wurde der Mod wahrscheinlich eine Ebene zu tief entpackt.

### Der Mod wurde ausgewählt, aber nichts hat sich geändert

Schließe das Spiel vollständig und öffne es erneut. Die Auswahl eines Mods lädt die Menüs, Scripts und Missionen, die bereits im Speicher sind, nicht neu.

### Das Menü ist defekt oder das Spiel schließt sich sofort

Aktiviere `safe_frontend=true` wie oben beschrieben und starte neu. Wenn das Spiel dann das Originalmenü erreicht, liegt das Problem in den Frontend-Assets des Mods oder in noch nicht implementierter Frontend-Unterstützung.

### Eine Mission verhält sich seltsam oder das Spiel stürzt ab

Aktiviere das gamelog, reproduziere das Problem und sieh dir Folgendes an:

```text
/storage/emulated/0/Simpsons Hit and Run/gamelog.txt
```

Das gamelog kann in den Optionen im Spiel aktiviert werden oder indem du dies in `Simpsons_configuration.txt` setzt:

```ini
enable_gamelog=true
```

Es zeichnet die aktive Konfiguration, Missionsabschnitte, fehlende Dateien, unbekannte Script-Befehle, Lua-Fehler und Absturzinformationen auf. Füge beim Melden eines Problems das gamelog aus derselben Sitzung, den Namen und die Version des Mods und eine kurze Beschreibung hinzu, wo genau es passiert ist. Ein Screenshot oder Video des Moments hilft mehr als eine dramatische Nacherzählung aus dem Polizeibericht von Springfield.

## Einschränkungen

Nicht jede Funktion von Lucas' Mod Launcher ist schon implementiert.

Insbesondere:

- Windows-DLLs und x86-Memory-Hooks können auf Android nicht laufen. Ihr Verhalten muss in der Engine neu implementiert werden.
- Manche Hacks im Zusammenhang mit benutzerdefinierten Charakteren, Verkehr, Trigger-Aktionen, Animationen, Bonusmissionen, Straßenverhalten, Statistiken und zusätzlichen internen Limits sind unvollständig oder nicht implementiert.
- Ein Mod kann laden und trotzdem später scheitern, wenn eine Mission eine Funktion verwendet, die die Portierung noch nicht unterstützt.
- Es ist nicht garantiert, dass Mods funktionieren, nur weil sie auf dem PC funktionieren. Die Kompatibilität verbessert sich, je mehr echte Mods getestet und die fehlenden Engine-Funktionen allgemein implementiert werden, statt einen Mod nach dem anderen zu patchen.

Wenn ein Mod scheitert, ist das gamelog der beste Ausgangspunkt. Es zeigt normalerweise, ob das Problem eine fehlende Datei, ein unbekannter Befehl, ein nicht unterstütztes Ziel oder eine nicht unterstützte Bedingung oder ein Absturz in der Engine ist.

## Erfolgreich getestete Mods

Das aktuelle Release wurde auf einem Gerät getestet mit:

- **Cops in Springfield** — Missionen, benutzerdefinierter Text und Stimmen, Geschäfte, Vorschauen in der Telefonzelle, Innenräume, Wiederholungswege und Gameplay.
- **Some Law Enforcement** — benutzerdefiniertes Menü, Laden eines neuen Spiels, Missionen, Dialoge und Gameplay.
- **Hell Inspector's Mod of Stupidity** — ein vollständiger Missions-Mod, auf dem Gerät bis zur finalen Mission gespielt, mit Passagieren, eigenen Bereichen und Wiederholungswegen. Er kann auch zusammen mit seinem Soundtrack-Mod als zweiter aktiver Mod laufen.
- **Skin-Mods im Allgemeinen** — Charakter-Skin-Mods laden und erscheinen wie erwartet im Spiel.

Andere Mods können funktionieren, besonders wenn sie dieselben Standardfunktionen verwenden, aber sie wurden nicht alle getestet.

## Verschlüsselte Mods: Warum diese Portierung sie nicht ausführen kann

Manche PC-Mods werden **verschlüsselt** verteilt. Ihre Autoren nutzen den Schutz, den Lucas' Mod Launcher vom Donut Team anbietet (genannt `EncryptionSupport`): Die Dateien des Mods sind durcheinandergewürfelt, wie eine abgeschlossene Kiste, und nur der offizielle Launcher auf dem PC besitzt den Schlüssel und den Mechanismus, um diese Kiste zu öffnen, während das Spiel läuft.

Diese Android-Portierung hat diesen Schlüssel nicht und wird nicht versuchen, die Verschlüsselung zu brechen oder zu umgehen. Dieser Schutz existiert, weil der Autor ihn gewählt hat, und ihn zu respektieren ist Teil des Respekts vor seiner Arbeit. Ohne den Schlüssel kann die Portierung die Missionen, Skripte oder Dateien des Mods schlicht nicht lesen — in der Kiste gibt es nichts, das sie öffnen darf.

Wenn du also einen verschlüsselten Mod auswählst, erkennt die Portierung die Verschlüsselung, zeigt eine kurze Warnung und setzt diesen Mod-Slot auf Vanilla zurück, statt abzustürzen oder die Warnung bei jedem Start zu wiederholen. Der andere Mod-Slot, falls du einen nutzt, funktioniert weiter.

Ein echtes Beispiel: **Operation Think of the Children** ist ein verschlüsselter Mod und wird genau so abgelehnt.

Was kannst du tun?

- Mods verwenden, die ohne Verschlüsselung verteilt werden — die meisten Mods sind so.
- Wenn ein Mod, den du liebst, verschlüsselt ist, den Autor um eine unverschlüsselte Version für andere Plattformen bitten. Nur der Autor kann das entscheiden.

## Credits

- Originale Konsolenportierungen für Nintendo Switch und PS Vita: [ZenoArrows/The-Simpsons-Hit-and-Run](https://github.com/ZenoArrows/The-Simpsons-Hit-and-Run)
- Grundlage der Android-Portierung: [Carlox33/The-Simpsons-Hit-and-Run-Android](https://github.com/Carlox33/The-Simpsons-Hit-and-Run-Android)
- Native Android-Mod-Unterstützung, Engine-Korrekturen, Speicherbehandlung und fortlaufende Entwicklung: dieses Repository.

Danke auch an die Mod-Autoren, deren Arbeit die fehlenden Teile aufzeigt. Jede defekte Mission in Springfield bringt der Engine etwas Neues bei.

## Mitwirken

Tests, Fehlerberichte und Code-Beiträge sind willkommen.

Füge für einen nützlichen Fehlerbericht Folgendes hinzu:

- Gerätemodell und Android-Version
- APK-Version
- Name und Version des Mods
- Ob Safe Frontend aktiviert war
- Was du getan hast, als das Problem auftrat
- `gamelog.txt` aus derselben Sitzung
- Ein Screenshot oder Video, falls möglich

Bitte lade keine originalen Spiel-Assets oder urheberrechtlich geschützten Mod-Dateien hoch, es sei denn, du hast das Recht, sie zu teilen.

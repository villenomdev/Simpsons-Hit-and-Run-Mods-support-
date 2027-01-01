[English](README.md) | [Português](README.pt-BR.md) | [Español](README.es.md) | [Italiano](README.it.md) | [Deutsch](README.de.md) | [简体中文](README.zh-CN.md) | [العربية](README.ar.md)

# The Simpsons: Hit & Run — Supporto alle mod su Android 🍩

Un porting Android di *The Simpsons: Hit & Run* con supporto nativo alle mod per PC.

Springfield è aperta: installa l'APK universale, usa la tua copia del gioco per PC, metti una mod nella cartella `mods` e selezionala nel gioco. Non servono launcher per desktop, DLL iniettate o esplorazioni in `Android/data`.

Viene pubblicato solo l'**APK universale**. Contiene le librerie sia `arm64-v8a` sia `armeabi-v7a`, quindi lo stesso download funziona sui moderni telefoni a 64 bit e sui dispositivi più vecchi a 32 bit.

## Cosa fa questo porting

Le mod per PC sono state create per Windows e, in molti casi, per le funzionalità fornite da Lucas' Mod Launcher. Questo progetto implementa le parti importanti di quell'ambiente direttamente nel motore Android, invece di cercare di eseguire codice Windows su un telefono.

Tra le caratteristiche principali:

- **Cartelle delle mod e archivi `.lmlm`** — metti l'una o l'altro nella cartella `mods`.
- **Supporto CustomFiles** — sostituzione di file singoli, reindirizzamento dei percorsi, `AdditionalFiles` e ricerca dei file senza distinzione tra maiuscole e minuscole sopra gli archivi `.rcf` originali.
- **Supporto Lua** — `CustomFiles.lua`, impostazioni delle mod, PathHandlers, file generati e gli script usati dalle mod supportate.
- **CustomText** — titoli delle missioni, briefing, obiettivi, popup e messaggi di fallimento provengono dalla mod, invece di lasciare che il testo originale si infiltri a Springfield.
- **Audio e dialoghi personalizzati** — voci, suoni delle auto, musica e file Ogg Vorbis della mod vengono caricati dalla mod stessa.
- **Negozi e interni personalizzati** — venditori della mod, conversazioni nei negozi, centri degli interni, richieste di uscita e ripristino del controllo del giocatore dopo l'ingresso in un interno.
- **Anteprime 3D nelle cabine telefoniche** — le auto della mod appaiono come veri profili laterali 3D sul piedistallo, invece di gusci neri vuoti.
- **Limiti personalizzati** — i limiti supportati, come il pool dei veicoli, possono essere aumentati dalla mod; le missioni lunghe non sono più limitate al vecchio tetto di 25 fasi.
- **Script delle missioni** — obiettivi, condizioni, checkpoint, trigger e altri comandi aggiuntivi usati dalle mod per PC.
- **Supporto ai menu** — frontend delle mod, sfondi statici della telecamera del menu e `NoMainMenuCameraAnimations` sono gestiti dal motore.
- **Correzioni di rendering** — riflessi ambientali sulla vernice delle auto e colori dei materiali che restano corretti nelle scene buie. Il sindaco Quimby è di nuovo giallo, come natura comanda.
- **Safe Frontend** — se il menu di una mod si comporta male, il gioco può usare il menu originale completo mantenendo attivo il resto della mod.
- **Gamelog diagnostico** — registri dettagliati per individuare file mancanti, comandi di script sconosciuti, fasi delle missioni, crash e altri problemi delle mod.

Questo è ancora un porting sperimentale. Viene testato con mod vere su hardware vero, ma ogni mod è un piccolo incidente stradale in attesa di succedere.

## Prima di iniziare

Ti servono:

1. L'APK universale dell'ultima release.
2. La tua copia della versione PC di *The Simpsons: Hit & Run*.
3. Una cartella di una mod o un file `.lmlm`, se vuoi giocare con le mod.

In questo repository e nell'APK non sono inclusi asset del gioco. Devi fornire i file della tua copia del gioco.

## Installazione

### 1. Installa l'APK

Scarica l'APK universale da **Releases** e installalo sul tuo dispositivo Android.

### 2. Avvia il gioco una volta

Apri il gioco e concedi l'autorizzazione di archiviazione che richiede.

### Perché non devi toccare `Android/data`

Nelle versioni più recenti di Android, la cartella privata di ogni app in `Android/data/` è bloccata: i gestori di file non possono sfogliare liberamente né copiare file nella cartella di un'altra app, il che rende dolorosa l'installazione dei file di gioco e delle mod. Questo porting evita completamente quella cartella.

Chiede invece l'autorizzazione **All files access** (accesso a tutti i file, `MANAGE_EXTERNAL_STORAGE`). Con questa autorizzazione concessa, il gioco legge e scrive in una normale cartella visibile nella memoria interna condivisa, `Internal storage/Simpsons Hit and Run/`, che qualsiasi gestore di file può aprire. I file di gioco, le mod, la configurazione, i salvataggi e `gamelog.txt` si trovano tutti lì, così puoi copiarli, sostituirli e farne il backup come qualsiasi altra cartella del telefono. Non servono root, computer né ricerche nelle cartelle protette di `Android/data`.

Se neghi l'autorizzazione, il gioco non può raggiungere quella cartella, quindi concedila prima di copiare i file di gioco.

Il gioco crea questa struttura:

```text
/storage/emulated/0/Simpsons Hit and Run/
├── files/                    <- original PC game files
├── mods/                     <- mod folders and .lmlm files
└── Simpsons_configuration/
    └── Simpsons_configuration.txt
```

Nella maggior parte dei gestori di file, `/storage/emulated/0/` viene semplicemente mostrato come **Internal storage** (memoria interna), quindi cerca:

```text
Internal storage/Simpsons Hit and Run/
```

### 3. Copia i file originali del gioco

Copia gli asset della tua copia per PC in:

```text
/storage/emulated/0/Simpsons Hit and Run/files/
```

Ciò include gli archivi `.rcf` e cartelle come `movies/`, per esempio:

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

L'insieme esatto dei file può variare a seconda della release e della lingua. Copia i dati di gioco così come si trovano nella tua installazione per PC.

### 4. Aggiungi una mod

Metti una cartella di una mod o un file `.lmlm` in:

```text
/storage/emulated/0/Simpsons Hit and Run/mods/
```

Esempi:

```text
mods/
├── Cops in Springfield/
│   ├── Meta.ini
│   └── CustomFiles/
└── Some Law Enforcement Mod.lmlm
```

Non seppellire la mod dentro cartelle extra. Per una mod estratta, `Meta.ini` e `CustomFiles` devono trovarsi direttamente nella cartella della mod stessa.

### 5. Seleziona la mod nel gioco

1. Avvia il gioco.
2. Apri **Options → Mods**.
3. Seleziona la mod con cui vuoi giocare.
4. Chiudi e riapri il gioco.

Il riavvio è importante. Le mod sostituiscono menu, script, missioni, suoni e altri dati mentre il gioco si carica, quindi la mod selezionata ha bisogno di un avvio pulito per caricarsi completamente.

Mettere una mod nella cartella `mods` non la attiva da solo. Seleziona **None / Vanilla** in **Options → Mods** e riavvia quando vuoi di nuovo il gioco originale. Vanilla significa davvero vanilla: nessun file viene preso dalle cartelle delle mod.

## Safe Frontend

Alcune mod sostituiscono l'intero menu principale. Se il menu di una mod è rotto, vuoto o va in crash prima che tu possa raggiungere le opzioni, attiva Safe Frontend.

Apri:

```text
/storage/emulated/0/Simpsons Hit and Run/Simpsons_configuration/Simpsons_configuration.txt
```

Imposta:

```ini
safe_frontend=true
```

Poi riavvia il gioco.

Con Safe Frontend attivo, il menu originale viene usato come un tutto coerente, mentre il gameplay della mod selezionata rimane attivo. Poiché l'intero albero degli asset del menu viene ignorato, vengono ignorate anche le modifiche a menu e HUD fornite tramite quegli asset.

Riportalo a `false` e riavvia per usare di nuovo il menu della mod stessa.

## Risoluzione dei problemi

### Il gioco non trova i file originali

Verifica che i file `.rcf` si trovino direttamente in:

```text
/storage/emulated/0/Simpsons Hit and Run/files/
```

Non devono trovarsi dentro un'altra cartella `files` annidata.

### La mod non appare in Options → Mods

Verifica che la cartella della mod o il file `.lmlm` si trovi direttamente in:

```text
/storage/emulated/0/Simpsons Hit and Run/mods/
```

Per una mod estratta, apri la sua cartella e conferma che `Meta.ini` sia lì. Se vedi un'altra cartella con lo stesso nome della mod al suo interno, probabilmente la mod è stata estratta un livello troppo in profondità.

### La mod è stata selezionata, ma non è cambiato nulla

Chiudi completamente il gioco e riaprilo. Selezionare una mod non ricarica menu, script e missioni già presenti in memoria.

### Il menu è rotto o il gioco si chiude subito

Attiva `safe_frontend=true` come descritto sopra e riavvia. Se il gioco raggiunge poi il menu originale, il problema è negli asset frontend della mod o in un supporto frontend non ancora implementato.

### Una missione si comporta in modo strano o il gioco va in crash

Attiva il gamelog, riproduci il problema ed esamina:

```text
/storage/emulated/0/Simpsons Hit and Run/gamelog.txt
```

Il gamelog può essere attivato dalle opzioni nel gioco o impostando questo in `Simpsons_configuration.txt`:

```ini
enable_gamelog=true
```

Registra la configurazione attiva, le fasi delle missioni, i file mancanti, i comandi di script sconosciuti, gli errori Lua e le informazioni sui crash. Quando segnali un problema, includi il gamelog della stessa sessione, il nome e la versione della mod e una breve descrizione di dove è successo esattamente. Uno screenshot o un video del momento aiuta più di un drammatico resoconto del bollettino della polizia di Springfield.

## Limitazioni

Non tutte le funzionalità di Lucas' Mod Launcher sono ancora implementate.

In particolare:

- Le DLL Windows e gli hook di memoria x86 non possono funzionare su Android. Il loro comportamento deve essere reimplementato nel motore.
- Alcuni hack che coinvolgono personaggi personalizzati, traffico, azioni dei trigger, animazioni, missioni bonus, comportamento delle strade, statistiche e ulteriori limiti interni sono incompleti o non implementati.
- Una mod può caricarsi e comunque fallire più tardi, quando una missione usa una funzionalità che il porting non supporta ancora.
- Le mod non hanno la garanzia di funzionare solo perché funzionano su PC. La compatibilità migliora man mano che vengono testate più mod vere e che le funzionalità mancanti del motore vengono implementate in modo generale, invece di essere corrette una mod alla volta.

Se una mod fallisce, il gamelog è il miglior punto di partenza. Di solito mostra se il problema è un file mancante, un comando sconosciuto, un obiettivo o una condizione non supportati, o un crash nel motore.

## Mod testate con successo

La release attuale è stata testata su dispositivo con:

- **Cops in Springfield** — missioni, testo e voci personalizzati, negozi, anteprime nelle cabine telefoniche, interni, percorsi di riprova e gameplay.
- **Some Law Enforcement** — menu personalizzato, caricamento di Nuova partita, missioni, dialoghi e gameplay.
- **Hell Inspector's Mod of Stupidity** — una mod di missioni completa, giocata su dispositivo fino alla missione finale, con passeggeri, aree personalizzate e percorsi di riprova. Può anche funzionare insieme alla sua mod della colonna sonora come seconda mod attiva.
- **Mod skin in generale** — le mod skin dei personaggi si caricano e compaiono nel gioco come previsto.

Altre mod possono funzionare, soprattutto se usano le stesse funzionalità standard, ma non sono state tutte testate.

## Mod cifrate: perché questo port non può eseguirle

Alcune mod per PC sono distribuite **cifrate**. I loro autori usano la protezione offerta da Lucas' Mod Launcher, del Donut Team (chiamata `EncryptionSupport`): i file della mod sono rimescolati, come una scatola chiusa a chiave, e solo il launcher ufficiale su PC ha la chiave e il meccanismo per aprire quella scatola mentre il gioco è in esecuzione.

Questo port Android non ha quella chiave e non cercherà di rompere o aggirare la cifratura. Quella protezione esiste perché l'autore l'ha scelta, e rispettarla fa parte del rispetto per il suo lavoro. Senza la chiave, il port semplicemente non può leggere le missioni, gli script o i file della mod: dentro la scatola non c'è nulla che possa aprire.

Quindi, quando selezioni una mod cifrata, il port rileva la cifratura, mostra un breve avviso e riporta quello slot mod a Vanilla, invece di chiudersi o ripetere l'avviso a ogni avvio. L'altro slot mod, se ne usi uno, continua a funzionare.

Un esempio reale: **Operation Think of the Children** è una mod cifrata e viene rifiutata esattamente così.

Cosa puoi fare?

- Usare mod distribuite senza cifratura: la maggior parte delle mod è così.
- Se una mod che ami è cifrata, chiedere all'autore una versione senza cifratura per altre piattaforme. Solo l'autore può deciderlo.

## Crediti

- Porting console originali per Nintendo Switch e PS Vita: [ZenoArrows/The-Simpsons-Hit-and-Run](https://github.com/ZenoArrows/The-Simpsons-Hit-and-Run)
- Base del porting Android: [Carlox33/The-Simpsons-Hit-and-Run-Android](https://github.com/Carlox33/The-Simpsons-Hit-and-Run-Android)
- Supporto nativo alle mod su Android, correzioni del motore, gestione dell'archiviazione e sviluppo continuo: questo repository.

Grazie anche agli autori delle mod il cui lavoro fa emergere i pezzi mancanti. Ogni missione rotta a Springfield insegna qualcosa di nuovo al motore.

## Contribuire

Test, segnalazioni di bug e contributi al codice sono benvenuti.

Per una segnalazione di bug utile, includi:

- Modello del dispositivo e versione di Android
- Versione dell'APK
- Nome e versione della mod
- Se Safe Frontend era attivo
- Cosa stavi facendo quando è successo il problema
- `gamelog.txt` della stessa sessione
- Uno screenshot o un video, se possibile

Non caricare asset originali del gioco o file di mod protetti da copyright, a meno che tu non abbia il diritto di condividerli.

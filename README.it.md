# ESPWebDAV per la FYSETC SD-WIFI — corretto e migliorato

🇬🇧 [English](README.md) · 🇮🇹 Italiano

Un firmware alternativo per la **FYSETC SD-WIFI** (la versione con il lettore di schede e il convertitore
USB-seriale integrato, ESP8285). Si infila nello slot SD di una stampante 3D e permette di mandare i
G-code via WiFi invece di spostare la scheda avanti e indietro.

È il firmware [ESPWebDAV di FYSETC](https://github.com/FYSETC/ESPWebDAV) (v1.1.1, a sua volta un fork di
[ardyesp/ESPWebDAV](https://github.com/ardyesp/ESPWebDAV)) con una serie di correzioni e qualche aggiunta.
Il modo di condividere la scheda con la stampante non cambia: la SD-WIFI tocca la scheda solo quando la
stampante non la usa da 20 secondi.

Firmware pronto: vedi [Releases](../../releases).

## Cosa cambia rispetto a FYSETC v1.1.1

**Bug che potevano bloccare il modulo, mandarlo in crash o rovinare i file**

1. Un client che si collega e non manda nulla (uno scanner di porte, un telefono che va in standby)
   bloccava il server fino al reset. Ora viene chiuso dopo 3 secondi.
2. Una richiesta WebDAV `LOCK` con un corpo più lungo di 1 KB scriveva fuori da un buffer. Anche le righe
   della richiesta e delle intestazioni HTTP ora hanno un limite.
3. La scheda veniva montata una sola volta, all'accensione. Dopo che la stampante (o il lettore di schede)
   ci aveva scritto, il modulo usava una copia vecchia della FAT e poteva sovrascrivere quei file. Ora la
   scheda viene rimontata ogni volta che la stampante l'ha usata, o se non viene usata da 5 secondi.
4. Un upload che rallentava un attimo veniva salvato con i dati spostati, senza nessun errore. Ora un
   blocco viene scritto solo quando è arrivato intero. Su una scheda frammentata (niente spazio libero
   contiguo) il file viene scritto in modo normale invece di fallire. Caricare un file vuoto ora lo svuota.
5. L'interrupt che sorveglia il chip-select della stampante girava dalla flash, quindi poteva mandare in
   crash il modulo mentre la flash veniva scritta (impostazioni, aggiornamento). Ora gira dalla IRAM.
6. La SdFat 1.x ridefinisce `F()` sull'ESP8266, quindi ogni stringa "in flash" stava in realtà in RAM.
   La `F()` del core è ripristinata: testi della pagina e risposte WebDAV restano in flash (circa 9 KB di
   RAM risparmiati in questa versione).

**Cose che non funzionavano**

7. Senza scheda SD all'accensione, il modulo non ci riprovava più fino al reset. Ora ci riprova a ogni
   richiesta.
8. Senza WiFi all'accensione (router ancora in avvio dopo un blackout) il modulo si arrendeva dopo 30
   secondi. Ora riprova ogni minuto, e si ricollega dopo una caduta del WiFi. `ip.gcode` viene riscritto
   solo se l'indirizzo cambia.
9. SSID e password con spazi, `;`, `*` o `\` ora funzionano, da `SETUP.INI` e da `M50`/`M51`. Un
   `SETUP.INI` salvato dal Blocco note di Windows (UTF-8 con BOM) viene letto correttamente. `PASSWORD`
   vuota significa rete aperta.
10. `DELETE` ora cancella anche le cartelle che contengono file.
11. `COPY` era annunciato ma non implementato: ora copia file e cartelle intere.
12. `MOVE` ora decodifica la destinazione (spazi, `+`, `%xx`) e rispetta `Overwrite`. Spostare o copiare
    una cartella dentro se stessa viene rifiutato invece di girare all'infinito.
13. I nomi con `&`, `<`, spazi e simili vengono codificati nelle risposte WebDAV (rompevano l'elenco dei
    file), e un `+` nel nome di un file non diventa più uno spazio.
14. I file hanno la data e l'ora vere (NTP), nel fuso orario impostato in `SETUP.INI`. Prima ogni file
    risultava del 1980 o del 2000.

**Novità**

15. **Una pagina web** per qualsiasi browser (`http://<IP del modulo>/`): elenco dei file (prima le
    cartelle, dimensione, data), download, upload con un pulsante o trascinando i file sulla pagina
    (avanzamento e velocità, chiede prima di sostituire un file), cancellazione di file e cartelle, spazio
    libero sulla scheda. In inglese, o in italiano se il browser è in italiano.
16. **Aggiornamento del firmware da quella pagina** (in fondo alla pagina principale). Non gira nulla in
    background, quindi non costa niente finché non lo si usa. Viene rifiutato mentre la stampante usa la
    scheda, e il modulo verifica che il file sia un firmware ESP8266 di questo progetto prima di passarci;
    altrimenti resta il firmware in uso.
17. **Diagnosi quando la scheda non si trova.** Sotto "No SD card" il modulo dice perché: il codice
    d'errore della scheda (anche dopo un secondo tentativo a 4 MHz), se qualcun altro sta muovendo le linee
    della scheda, se il modulo riesce a portare ogni linea alta e bassa, e la propria tensione di
    alimentazione. Se con il clock più lento funziona, il modulo resta a quella velocità.

## Prima installazione (cavo USB)

1. Scarica `sd-wifi-webdav-<versione>.bin` da [Releases](../../releases).
2. Metti l'interruttore del modulo su **USB2UART**.
3. Tieni premuto **FLSH**, collega il modulo al computer con il cavo USB, rilascia FLSH.
4. Scrivi il firmware all'indirizzo 0, per esempio con [esptool](https://github.com/espressif/esptool):
   ```
   esptool.py --port COM3 write_flash 0x0 sd-wifi-webdav-<versione>.bin
   ```
   (`/dev/ttyUSB0` su Linux, `/dev/cu.usbserial-…` su macOS.)
5. Premi **RST** per avviarlo.
6. **Stacca il modulo e ricollegalo una volta.** Subito dopo un caricamento via USB l'ESP8266 rifiuta gli
   aggiornamenti via WiFi ("Invalid bootstrapping state") finché non gli si toglie la corrente.

Le versioni successive si installano dalla pagina web.

## Configurazione

La scheda deve essere FAT16 o FAT32 (l'exFAT non è supportato: vedi Limiti).

**SETUP.INI** nella radice della scheda (esempio in [`ini/`](ini/SETUP.INI)):

```
SSID=La mia rete
PASSWORD=la mia password
TIMEZONE=+1
DST=EU
```

- `TIMEZONE` (facoltativo): scostamento da UTC nell'ora solare, per esempio `+1`, `-5`, `+5:30`.
  Predefinito `+1`.
- `DST` (facoltativo): regola dell'ora legale, `EU`, `US` o `NONE`. Predefinito `EU`.

WiFi e fuso orario vengono salvati nel modulo: restano anche se il file viene tolto.

**Comandi seriali** (interruttore su USB2UART, 115200 baud): `M50 <ssid>`, `M51 <password>`, `M52`
(collega), `M53` (stato). Il modulo scrive il suo indirizzo IP sulla seriale e nel file `ip.gcode` sulla
scheda: "stampando" quel file l'indirizzo compare sul display della stampante.

## Uso

- **Browser**: apri `http://<IP del modulo>/`.
- **Come unità di rete (WebDAV)**: Esplora file di Windows `\\<IP del modulo>\DavWWWRoot`, oppure Connetti
  unità di rete. Finder di macOS: Vai → Connessione al server → `http://<IP del modulo>/`. File manager
  Linux: `dav://<IP del modulo>/`.

**Con la stampante**

- Dopo aver caricato un file, aggiorna/inizializza la scheda dal menu della stampante prima di stampare,
  così la stampante rilegge la scheda e vede il file nuovo.
- Mentre la stampante usa la scheda (stampa, menu SD aperto) e per 20 secondi dopo, il modulo risponde
  "La stampante sta usando la SD".
- Non aprire il menu SD della stampante durante un upload: la scheda verrebbe pilotata da tutti e due
  insieme. Il modulo non può impedirlo, perché la stampante non chiede il permesso.

**Stampanti provate**

- **Creality Ender 3 V3 SE (firmware originale): non funziona con il modulo inserito nella stampante.**
  La stampante legge la scheda attraverso il modulo, il modulo invece no: la scheda non risponde al primo
  comando (errore 0x20), anche a 4 MHz, con la scheda appena reinserita, con l'alimentazione USB e con lo
  switch su USB2UART. Tutte le linee si possono pilotare, nessun altro le muove e l'alimentazione è 3,5 V;
  fuori dalla stampante lo stesso modulo con la stessa scheda funziona. La causa probabile è che la
  stampante tenga pilotate le uscite della SD anche da ferma (clock basso, MOSI e CS alti), così i segnali
  del modulo non arrivano puliti alla scheda. Il firmware originale FYSETC condivide il bus allo stesso
  modo, quindi non dovrebbe andare meglio. Le prove con altre stampanti sono benvenute.

## Limiti

- I nomi di file con lettere accentate compaiono come `?` e non si possono creare (SdFat 1.x).
- Le schede exFAT (quasi tutte quelle da 64 GB in su) vanno riformattate in FAT32.
- Un client alla volta; upload a circa 250 KB/s.
- Nessuna password: chiunque sia sulla tua WiFi può leggere e modificare la scheda.
- Lo spazio libero si calcola leggendo tutta la FAT: circa 4 secondi su una scheda da 8 GB. Viene
  ricalcolato solo dopo una modifica.

## Compilare

**PlatformIO** (consigliato): `pio run`, caricamento con `pio run -t upload`. Le versioni sono fissate in
[`platformio.ini`](platformio.ini): core ESP8266 2.4.2 (`espressif8266@1.8.0`) e SdFat 1.1.4. I core più
recenti non compilano con la SdFat 1.x.

**Arduino IDE**: i sorgenti sono nella radice come prima. Usa il core ESP8266 **2.4.2**, la SdFat
**1.1.4** e la scheda "Generic ESP8285 Module".

Il firmware contiene il contrassegno `FYSETC-SDWIFI-FW1`: l'aggiornamento dalla pagina rifiuta i file che
non ce l'hanno. Lascialo se compili una tua versione.

## Prove

[`tests/`](tests) contiene le prove usate sul modulo vero (creano e cancellano le proprie cartelle sulla
scheda):

- `python3 tests/test_webdav.py <ip>`: 16 controlli WebDAV (upload, upload lenti e interrotti, nomi
  strani, COPY/MOVE/DELETE, LOCK con corpo lungo, client muto, date NTP).
- `python3 tests/test_page.py <ip> <firmware.bin>`: la pagina web in un browser vero (Playwright), con
  un aggiornamento del firmware alla fine.

## Licenza

GPL-3.0, come [ardyesp/ESPWebDAV](https://github.com/ardyesp/ESPWebDAV) da cui deriva. Vedi
[LICENSE](LICENSE).

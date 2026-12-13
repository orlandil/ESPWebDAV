// WebDAV server using ESP8266 and SD card filesystem
// Targeting Windows 7 Explorer WebDav

#include <ESP8266WiFi.h>
#include <SPI.h>
#include <SdFat.h>
#include <Hash.h>
#include <time.h>
#include "ESPWebDAV.h"
#include "sdControl.h"
#include "timezone.h"
#include <Updater.h>

// Present in every firmware of this project: an update without it is refused
static const char FW_MARK[] PROGMEM = "FYSETC-SDWIFI-FW1";

#define ALLOW_ALL	"OPTIONS,GET,HEAD,PUT,DELETE,MKCOL,COPY,MOVE,PROPFIND,PROPPATCH,LOCK,UNLOCK"

// define cal constants
const char *months[]  = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
const char *wdays[]  = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};


// ------------------------
void ESPWebDAV::configureSD(int chipSelectPin, SPISettings spiSettings) {
// ------------------------
	_cs = chipSelectPin;
	_spi = spiSettings;
}

// ------------------------
void ESPWebDAV::begin(int serverPort) {
// ------------------------
	if(server) return;
	server = new WiFiServer(serverPort);
	server->begin();
}

// ------------------------
// The card is mounted again when the other SPI master (printer) has used it since our
// last mount, or when we have not touched it for a while (it may have been swapped or
// written through the card reader): otherwise SdFat would keep a stale copy of the FAT
// and could overwrite what the other side wrote. A failed mount is retried next time.
bool ESPWebDAV::mountSD() {
// ------------------------
	uint32_t ext = sdcontrol.externalCount();
	if(!_mounted || ext != _mountExt || millis() - _lastUse > SD_REMOUNT_IDLE_MS) {
		_mounted = sd.begin(_cs, _spi);
		_mountError = "";
		if(!_mounted) {
			// say why: card error at full speed, then try once more slowly
			// (the printer's traces on the same lines may not like 40 MHz)
			char buf[96];
			uint8_t code = sd.cardErrorCode();
			snprintf(buf, sizeof(buf), "card error 0x%02X (data 0x%02X) at full speed",
				code, (unsigned)sd.cardErrorData());
			_mountError = buf;
			if(code == 0) _mountError += ": card answers, but no FAT16/FAT32 partition";
			_mounted = sd.begin(_cs, SD_SCK_MHZ(4));
			if(_mounted) {
				_spi = SD_SCK_MHZ(4);
				DBG_PRINTLN("SD card mounted at 4 MHz: staying at that speed");
			} else {
				snprintf(buf, sizeof(buf), "; at 4 MHz: card error 0x%02X (data 0x%02X)",
					sd.cardErrorCode(), (unsigned)sd.cardErrorData());
				_mountError += buf;
				_mountError += "\nLines: ";
				_mountError += sdcontrol.probeLines();
			}
		}
		if(_mounted) _mountError = "";
		_mountExt = ext;
		if(!_mounted && !_mountFailLogged) {
			DBG_PRINTLN("SD card not found (or not FAT16/FAT32)");
			DBG_PRINTLN(_mountError);
		}
		if(_mounted && _mountFailLogged)
			DBG_PRINTLN("SD card mounted");
		_mountFailLogged = !_mounted;
	}
	_lastUse = millis();
	return _mounted;
}


// ------------------------
void ESPWebDAV::handleNotFound() {
// ------------------------
	String message = "Not found\n";
	message += "URI: ";
	message += uri;
	message += " Method: ";
	message += method;
	message += "\n";

	sendHeader("Allow", ALLOW_ALL);
	send("404 Not Found", "text/plain", message);
	DBG_PRINTLN("404 Not Found");
}



// ------------------------
void ESPWebDAV::handleReject(String rejectMessage)	{
// ------------------------
	DBG_PRINT("Rejecting request: "); DBG_PRINTLN(rejectMessage);

	// handle options
	if(method.equals("OPTIONS"))
		return handleOptions(RESOURCE_NONE);

	// handle properties
	if(method.equals("PROPFIND"))	{
		discardBody(contentLengthHeader.toInt());
		sendHeader("Allow", "PROPFIND,OPTIONS,DELETE,COPY,MOVE");
		setContentLength(CONTENT_LENGTH_UNKNOWN);
		send("207 Multi-Status", "application/xml;charset=utf-8", "");
		sendContent(F("<?xml version=\"1.0\" encoding=\"utf-8\"?><D:multistatus xmlns:D=\"DAV:\"><D:response><D:href>/</D:href><D:propstat><D:status>HTTP/1.1 200 OK</D:status><D:prop><D:getlastmodified>Fri, 30 Nov 1979 00:00:00 GMT</D:getlastmodified><D:getetag>\"3333333333333333333333333333333333333333\"</D:getetag><D:resourcetype><D:collection/></D:resourcetype></D:prop></D:propstat></D:response>"));

		if(depthHeader.equals("1"))	{
			sendContent(F("<D:response><D:href>/"));
			sendContent(urlEncodePath(rejectMessage));
			sendContent(F("</D:href><D:propstat><D:status>HTTP/1.1 200 OK</D:status><D:prop><D:getlastmodified>Fri, 01 Apr 2016 16:07:40 GMT</D:getlastmodified><D:getetag>\"2222222222222222222222222222222222222222\"</D:getetag><D:resourcetype/><D:getcontentlength>0</D:getcontentlength><D:getcontenttype>application/octet-stream</D:getcontenttype></D:prop></D:propstat></D:response>"));
		}

		sendContent(F("</D:multistatus>"));
		return;
	}

	// anything else (also a browser): say why
	send("503 Service Unavailable", "text/plain; charset=utf-8", rejectMessage + "\n");
}




// set http_proxy=http://localhost:36036
// curl -v -X PROPFIND -H "Depth: 1" http://Rigidbot/Old/PipeClip.gcode
// Test PUT a file: curl -v -T c.txt -H "Expect:" http://Rigidbot/c.txt
// C:\Users\gsbal>curl -v -X LOCK http://Rigidbot/EMA_CPP_TRCC_Tutorial/Consumer.cpp -d "<?xml version=\"1.0\" encoding=\"utf-8\" ?><D:lockinfo xmlns:D=\"DAV:\"><D:lockscope><D:exclusive/></D:lockscope><D:locktype><D:write/></D:locktype><D:owner><D:href>CARBON2\gsbal</D:href></D:owner></D:lockinfo>"
// ------------------------
void ESPWebDAV::handleRequest(String reason)	{
// ------------------------
	// addresses of the device itself, not files on the card
	if(path.equals("/_update") && method.equals("POST"))
		return handleUpdate();

	// the card cannot be used now (printer using it, no card)
	if(reason.length())
		return handleReject(reason);

	if(path.equals("/_space") && method.equals("GET"))
		return handleSpace();

	ResourceType resource = RESOURCE_NONE;

	// does uri refer to a file or directory or a null?
	FatFile tFile;
	if(tFile.open(sd.vwd(), path.c_str(), O_READ))	{
		resource = tFile.isDir() ? RESOURCE_DIR : RESOURCE_FILE;
		tFile.close();
	}

	DBG_PRINT("\r\nm: "); DBG_PRINT(method);
	DBG_PRINT(" r: "); DBG_PRINT(resource);
	DBG_PRINT(" u: "); DBG_PRINTLN(uri);

	// add header that gets sent everytime
	sendHeader("DAV", "1, 2");

	// handle properties
	if(method.equals("PROPFIND"))
		return handleProp(resource);

	if(method.equals("GET"))
		return handleGet(resource, true);

	if(method.equals("HEAD"))
		return handleGet(resource, false);

	// handle options
	if(method.equals("OPTIONS"))
		return handleOptions(resource);

	// handle file create/uploads
	if(method.equals("PUT"))
		return handlePut(resource);

	// handle file locks
	if(method.equals("LOCK"))
		return handleLock(resource);

	if(method.equals("UNLOCK"))
		return handleUnlock(resource);

	if(method.equals("PROPPATCH"))
		return handlePropPatch(resource);

	// directory creation
	if(method.equals("MKCOL"))
		return handleDirectoryCreate(resource);

	// move a file or directory
	if(method.equals("MOVE"))
		return handleMove(resource);

	// copy a file or directory
	if(method.equals("COPY"))
		return handleCopy(resource);

	// delete a file or directory
	if(method.equals("DELETE"))
		return handleDelete(resource);

	// if reached here, means its a 404
	handleNotFound();
}



// ------------------------
void ESPWebDAV::handleOptions(ResourceType resource)	{
// ------------------------
	DBG_PRINTLN("Processing OPTION");
	sendHeader("Allow", ALLOW_ALL);
	send("200 OK", NULL, "");
}



// ------------------------
void ESPWebDAV::handleLock(ResourceType resource)	{
// ------------------------
	DBG_PRINTLN("Processing LOCK");

	// read the body (at most what fits in the buffer, the rest is thrown away)
	size_t contentLen = contentLengthHeader.toInt();
	uint8_t buf[1024];
	size_t toRead = contentLen < sizeof(buf) - 1 ? contentLen : sizeof(buf) - 1;
	size_t numRead = readFully(buf, toRead);
	if(numRead == toRead && contentLen > toRead)
		discardBody(contentLen - toRead);
	buf[numRead] = 0;

	// does URI refer to an existing resource
	if(resource == RESOURCE_NONE)
		return handleNotFound();

	sendHeader("Allow", ALLOW_ALL);
	sendHeader("Lock-Token", "<urn:uuid:26e57cb3-834d-191a-00de-000042bdecf9>");

	if(numRead == 0)
		return handleNotFound();

	String inXML = String((char*) buf);
	int startIdx = inXML.indexOf("<D:href>");
	int endIdx = inXML.indexOf("</D:href>");
	if(startIdx < 0 || endIdx < 0 || endIdx < startIdx)
		return handleNotFound();

	String lockUser = inXML.substring(startIdx + 8, endIdx);
	String resp1 = F("<?xml version=\"1.0\" encoding=\"utf-8\"?><D:prop xmlns:D=\"DAV:\"><D:lockdiscovery><D:activelock><D:locktype><write/></D:locktype><D:lockscope><exclusive/></D:lockscope><D:locktoken><D:href>urn:uuid:26e57cb3-834d-191a-00de-000042bdecf9</D:href></D:locktoken><D:lockroot><D:href>");
	String resp2 = F("</D:href></D:lockroot><D:depth>infinity</D:depth><D:owner><a:href xmlns:a=\"DAV:\">");
	String resp3 = F("</a:href></D:owner><D:timeout>Second-3600</D:timeout></D:activelock></D:lockdiscovery></D:prop>");

	send("200 OK", "application/xml;charset=utf-8", resp1 + urlEncodePath(uri) + resp2 + lockUser + resp3);
}



// ------------------------
void ESPWebDAV::handleUnlock(ResourceType resource)	{
// ------------------------
	DBG_PRINTLN("Processing UNLOCK");
	sendHeader("Allow", ALLOW_ALL);
	sendHeader("Lock-Token", "<urn:uuid:26e57cb3-834d-191a-00de-000042bdecf9>");
	send("204 No Content", NULL, "");
}



// ------------------------
void ESPWebDAV::handlePropPatch(ResourceType resource)	{
// ------------------------
	DBG_PRINTLN("PROPPATCH forwarding to PROPFIND");
	handleProp(resource);
}



// ------------------------
void ESPWebDAV::handleProp(ResourceType resource)	{
// ------------------------
	DBG_PRINTLN("Processing PROPFIND");
	// the request body (which properties) is not used, but it must be read:
	// closing with unread data resets the connection and the client loses the reply
	discardBody(contentLengthHeader.toInt());

	// check depth header
	DepthType depth = DEPTH_NONE;
	if(depthHeader.equals("1"))
		depth = DEPTH_CHILD;
	else if(depthHeader.equalsIgnoreCase("infinity"))
		depth = DEPTH_ALL;

	DBG_PRINT("Depth: "); DBG_PRINTLN(depth);

	// does URI refer to an existing resource
	if(resource == RESOURCE_NONE)
		return handleNotFound();

	if(resource == RESOURCE_FILE)
		sendHeader("Allow", ALLOW_ALL);
	else
		sendHeader("Allow", "OPTIONS,GET,HEAD,DELETE,MKCOL,COPY,MOVE,PROPFIND,PROPPATCH,LOCK,UNLOCK");

	setContentLength(CONTENT_LENGTH_UNKNOWN);
	send("207 Multi-Status", "application/xml;charset=utf-8", "");
	sendContent(F("<?xml version=\"1.0\" encoding=\"utf-8\"?>"));
	sendContent(F("<D:multistatus xmlns:D=\"DAV:\">"));

	// open this resource
	SdFile baseFile;
	baseFile.open(path.c_str(), O_READ);
	sendPropResponse(false, &baseFile);

	if((resource == RESOURCE_DIR) && (depth == DEPTH_CHILD))	{
		// append children information to message
		SdFile childFile;
		while(childFile.openNext(&baseFile, O_READ)) {
			yield();
			sendPropResponse(true, &childFile);
			childFile.close();
		}
	}

	baseFile.close();
	sendContent(F("</D:multistatus>"));
}



// ------------------------
void ESPWebDAV::sendPropResponse(boolean recursing, FatFile *curFile)	{
// ------------------------
	char buf[255];
	curFile->getName(buf, sizeof(buf));

	String fullResPath = uri;

	if(recursing)
		if(fullResPath.endsWith("/"))
			fullResPath += String(buf);
		else
			fullResPath += "/" + String(buf);

	// get file modified time
	dir_t dir;
	curFile->dirEntry(&dir);

	// convert to required format: FAT holds local time, WebDAV wants GMT
	tm tmStr = {};
	tmStr.tm_hour = FAT_HOUR(dir.lastWriteTime);
	tmStr.tm_min = FAT_MINUTE(dir.lastWriteTime);
	tmStr.tm_sec = FAT_SECOND(dir.lastWriteTime);
	tmStr.tm_year = FAT_YEAR(dir.lastWriteDate) - 1900;
	tmStr.tm_mon = FAT_MONTH(dir.lastWriteDate) - 1;
	tmStr.tm_mday = FAT_DAY(dir.lastWriteDate);
	time_t t2t = mktime(&tmStr);	// read as if it were UTC
	t2t -= tzLocalOffset(t2t - tzStandardOffsetSec());
	tm *gTm = gmtime(&t2t);

	// Tue, 13 Oct 2015 17:07:35 GMT
	sprintf(buf, "%s, %02d %s %04d %02d:%02d:%02d GMT", wdays[gTm->tm_wday], gTm->tm_mday, months[gTm->tm_mon], gTm->tm_year + 1900, gTm->tm_hour, gTm->tm_min, gTm->tm_sec);
	String fileTimeStamp = String(buf);


	// send the XML information about thyself to client
	sendContent(F("<D:response><D:href>"));
	// append full file path (percent-encoded: spaces, '&', '<'... must not reach the XML as they are)
	sendContent(urlEncodePath(fullResPath));
	sendContent(F("</D:href><D:propstat><D:status>HTTP/1.1 200 OK</D:status><D:prop><D:getlastmodified>"));
	// append modified date
	sendContent(fileTimeStamp);
	sendContent(F("</D:getlastmodified><D:getetag>"));
	// append unique tag generated from full path
	sendContent("\"" + sha1(fullResPath + fileTimeStamp) + "\"");
	sendContent(F("</D:getetag>"));

	if(curFile->isDir())
		sendContent(F("<D:resourcetype><D:collection/></D:resourcetype>"));
	else	{
		sendContent(F("<D:resourcetype/><D:getcontentlength>"));
		// append the file size
		sendContent(String(curFile->fileSize()));
		sendContent(F("</D:getcontentlength><D:getcontenttype>"));
		// append correct file mime type
		sendContent(getMimeType(fullResPath));
		sendContent(F("</D:getcontenttype>"));
	}
	sendContent(F("</D:prop></D:propstat></D:response>"));
}




// ------------------------
void ESPWebDAV::handleGet(ResourceType resource, bool isGet)	{
// ------------------------
	DBG_PRINTLN("Processing GET");

	// a folder opened from a browser: list its contents
	if(resource == RESOURCE_DIR)
		return handleDirPage(isGet);

	// does URI refer to an existing file resource
	if(resource != RESOURCE_FILE)
		return handleNotFound();

	SdFile rFile;
	long tStart = millis();
	uint8_t buf[1460];
	rFile.open(path.c_str(), O_READ);

	sendHeader("Allow", ALLOW_ALL);
	size_t fileSize = rFile.fileSize();
	setContentLength(fileSize);
	String contentType = getMimeType(uri);
	if(uri.endsWith(".gz") && contentType != "application/x-gzip" && contentType != "application/octet-stream")
		sendHeader("Content-Encoding", "gzip");

	send("200 OK", contentType.c_str(), "");

	if(isGet)	{
		// send the file
		while(rFile.available())	{
			// SD read speed ~ 17sec for 4.5MB file
			int numRead = rFile.read(buf, sizeof(buf));
			if(numRead <= 0) break;
			if(client.write(buf, numRead) == 0) break;	// client gone
		}
	}

	rFile.close();
	DBG_PRINT("File "); DBG_PRINT(fileSize); DBG_PRINT(" bytes sent in: "); DBG_PRINT((millis() - tStart)/1000); DBG_PRINTLN(" sec");
}



// ------------------------
// HTML page with the contents of a folder, for an ordinary browser (folders first):
// download, upload (button or drag and drop), delete, free space; in the root also
// the firmware update
void ESPWebDAV::handleDirPage(bool isGet)	{
// ------------------------
	if(!isGet) {
		send("200 OK", "text/html; charset=utf-8", "");
		return;
	}

	String base = uri;
	if(!base.endsWith("/")) base += "/";

	sendHeader("Cache-Control", "no-store");
	setContentLength(CONTENT_LENGTH_UNKNOWN);
	send("200 OK", "text/html; charset=utf-8", "");

	String out;
	out.reserve(1200);
	out += F("<!DOCTYPE html><html lang=\"en\"><head><meta charset=\"utf-8\">"
		"<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>SD-WIFI ");
	out += htmlEscape(base);
	out += F("</title><style>body{font-family:system-ui,sans-serif;margin:1em auto;max-width:860px;padding:0 1em;color:#222}"
		"h1{font-size:1.2em;word-break:break-all;margin-bottom:.2em}table{border-collapse:collapse;width:100%}"
		"td,th{padding:.35em .5em;border-bottom:1px solid #ddd;text-align:left}td.n{text-align:right;white-space:nowrap}"
		"th.n{text-align:right}a{color:#0b6a75;text-decoration:none}a:hover{text-decoration:underline}"
		"td.x{width:1%}button.x{border:0;background:none;color:#b33;font-size:1.1em;cursor:pointer;padding:0 .3em}"
		"#dz{border:2px dashed #9bb;border-radius:8px;padding:1em;text-align:center;margin:.8em 0;color:#466}"
		"#dz.on{background:#e6f4f5;border-color:#0b6a75}#dz label{color:#0b6a75;cursor:pointer;text-decoration:underline}"
		"progress{width:100%}#ms{min-height:1.2em}.err{color:#b33}p.i{color:#777;font-size:.85em}"
		"details{margin-top:2em;color:#555}</style></head><body><h1><span data-t>SD card:</span> ");
	out += htmlEscape(base);
	out += F("</h1><div id=\"sp\" class=\"i\">&nbsp;</div>");
	if(base != "/") {
		String parent = base.substring(0, base.length() - 1);
		parent = parent.substring(0, parent.lastIndexOf('/') + 1);
		out += F("<p><a href=\"");
		out += urlEncodePath(parent);
		out += F("\">&#8593; <span data-t>Parent folder</span></a></p>");
	}
	out += F("<div id=\"dz\"><span data-t>Drop files here to upload them, or</span> <label><span data-t>choose them</span>"
		"<input id=\"fi\" type=\"file\" multiple hidden></label>"
		"<div id=\"pg\" hidden><progress id=\"pb\" max=\"100\"></progress></div><div id=\"ms\"></div></div>"
		"<table><tr><th data-t>Name</th><th class=\"n\" data-t>Size</th><th class=\"n\" data-t>Modified</th><th></th></tr>");

	FatFile dir, f;
	int count = 0;
	char name[255];
	char tmp[24];
	if(dir.open(sd.vwd(), path.c_str(), O_READ)) {
		for(int pass = 0; pass < 2; pass++) {	// 0 = folders, 1 = files
			dir.rewind();
			while(f.openNext(&dir, O_READ)) {
				yield();
				bool isDir = f.isDir();
				if(isDir != (pass == 0)) { f.close(); continue; }
				f.getName(name, sizeof(name));
				dir_t d;
				f.dirEntry(&d);
				uint32_t size = f.fileSize();
				f.close();
				count++;

				String esc = htmlEscape(name);
				out += F("<tr><td><a href=\"");
				out += urlEncodePath(base + name);
				if(isDir) out += '/';
				out += F("\">");
				out += esc;
				if(isDir) out += '/';
				out += F("</a></td><td class=\"n\">");
				if(!isDir) {
					if(size < 1024) snprintf(tmp, sizeof(tmp), "%u B", (unsigned)size);
					else if(size < 1024UL * 1024) snprintf(tmp, sizeof(tmp), "%u.%u KB", (unsigned)(size / 1024), (unsigned)(size % 1024 * 10 / 1024));
					else snprintf(tmp, sizeof(tmp), "%u.%u MB", (unsigned)(size / 1048576), (unsigned)(size % 1048576 * 10 / 1048576));
					out += tmp;
				}
				out += F("</td><td class=\"n\">");
				snprintf(tmp, sizeof(tmp), "%04d-%02d-%02d %02d:%02d", FAT_YEAR(d.lastWriteDate), FAT_MONTH(d.lastWriteDate),
					FAT_DAY(d.lastWriteDate), FAT_HOUR(d.lastWriteTime), FAT_MINUTE(d.lastWriteTime));
				out += tmp;
				out += F("</td><td class=\"x\"><button class=\"x\" title=\"Delete\" data-n=\"");
				out += esc;
				out += isDir ? F("\" data-d=\"1\">&#10005;</button></td></tr>") : F("\">&#10005;</button></td></tr>");

				if(out.length() > 1000) {
					sendContent(out);
					out = "";
				}
			}
		}
		dir.close();
	}
	out += F("</table>");
	if(count == 0) out += F("<p data-t>Empty folder.</p>");
	out += F("<p class=\"i\" data-t>After uploading a file, refresh the card from the printer's menu before printing. "
		"While the printer is using the card (and for 20 seconds afterwards) the SD-WIFI does not answer.</p>");
	if(base == "/")
		out += F("<details><summary data-t>Update the SD-WIFI firmware</summary><p><span data-t>Choose the .bin file of this "
			"project. Do not do it while the printer is printing.</span> "
			"<input id=\"fw\" type=\"file\" accept=\".bin\"></p><div id=\"fm\"></div></details>");
	sendContent(out);
	out = "";

	// Script. Texts are written in English; t() translates them when the browser
	// language is Italian (dictionary I, keyed by the English text, {0} {1} = values).
	sendContent(F("<script>"
		"const I=/^it\\b/i.test(navigator.language)?{"
		"'SD card:':'Scheda SD:','Parent folder':'Cartella superiore',"
		"'Drop files here to upload them, or':'Trascina qui i file da caricare oppure','choose them':'sceglili',"
		"'Name':'Nome','Size':'Dimensione','Modified':'Modificato','Delete':'Cancella','Empty folder.':'Cartella vuota.',"
		"\"After uploading a file, refresh the card from the printer's menu before printing. While the printer is using the card (and for 20 seconds afterwards) the SD-WIFI does not answer.\":"
		"'Dopo aver caricato un file, sulla stampante aggiorna la scheda dal menu prima di stampare. Mentre la stampante usa la SD (e per 20 secondi dopo) la SD-WIFI non risponde.',"
		"'Update the SD-WIFI firmware':'Aggiorna il firmware della SD-WIFI',"
		"'Choose the .bin file of this project. Do not do it while the printer is printing.':'Scegli il file .bin di questo progetto. Non farlo mentre la stampante stampa.',"
		"'Free space: {0} of {1}':'Spazio libero: {0} di {1}',"
		"'\"{0}\" already exists: replace it?':'\"{0}\" c\\'è già: sostituirlo?',"
		"'Delete the folder \"{0}\" and everything in it?':'Cancellare la cartella \"{0}\" con tutto il contenuto?',"
		"'Delete \"{0}\"?':'Cancellare \"{0}\"?','Update the firmware with \"{0}\"?':'Aggiornare il firmware con \"{0}\"?',"
		"'Sending...':'Invio...','Not updated: {0}':'Non aggiornato: {0}',"
		"'Updated. The SD-WIFI restarts: reload the page in 30 seconds.':'Aggiornato. La SD-WIFI si riavvia: ricarica la pagina tra 30 secondi.',"
		"'connection lost':'collegamento interrotto','error {0}':'errore {0}',"
		"'The printer is using the SD card - try again in 20 seconds':'La stampante sta usando la SD - riprova tra 20 secondi',"
		"'No SD card (or not FAT16-FAT32)':'Nessuna scheda SD (o non FAT16-FAT32)',"
		"'The printer is using the SD card: update when it is idle':'La stampante sta usando la SD: aggiorna a stampante ferma',"
		"'File too large for this board':'File troppo grande per questa scheda','Transfer interrupted':'Trasferimento interrotto',"
		"'Not an ESP8266 firmware':'Non è un firmware per ESP8266','Not an SD-WIFI firmware (marker missing)':'Non è un firmware della SD-WIFI (manca il contrassegno)',"
		"'Flash write error':'Errore di scrittura nella flash','Update failed':'Aggiornamento non riuscito',"
		"'Unable to delete':'Impossibile cancellare','Timed out waiting for data':'Dati non arrivati in tempo',"
		"'Write data failed (card full?)':'Errore di scrittura (scheda piena?)','Unable to create a new file':'Impossibile creare il file'"
		"}:{};"
		"function t(s,...a){return (I[s]||s).replace(/\\{(\\d)\\}/g,(m,i)=>a[i])}"
		"if(I.Name)document.documentElement.lang='it';"
		"document.querySelectorAll('[data-t]').forEach(e=>e.textContent=t(e.textContent.trim()));"
		"document.querySelectorAll('[title]').forEach(e=>e.title=t(e.title));"
		"const B=location.pathname.endsWith('/')?location.pathname:location.pathname+'/',$=i=>document.getElementById(i),"
		"names=[...document.querySelectorAll('button[data-n]')].map(b=>b.dataset.n);"
		"function size(m){return m>=1024?(m/1024).toFixed(1)+' GB':m+' MB'}"
		"fetch('/_space').then(r=>r.json()).then(j=>{$('sp').textContent=t('Free space: {0} of {1}',size(j.free),size(j.total))}).catch(()=>{});"
		"function msg(s,e){$('ms').textContent=s;$('ms').className=e?'err':''}"
		"function send(f,url,method){return new Promise(res=>{const x=new XMLHttpRequest(),t0=Date.now();"
		"x.open(method,url);$('pg').hidden=false;"
		"x.upload.onprogress=e=>{if(!e.lengthComputable)return;$('pb').value=e.loaded*100/e.total;"
		"const s=(Date.now()-t0)/1000;msg(f.name+': '+Math.round(e.loaded*100/e.total)+' %'+(s>1?' ('+Math.round(e.loaded/1024/s)+' KB/s)':''))};"
		"x.onload=()=>res(x.status<300?'':t((x.responseText||'').trim()||t('error {0}',x.status)));"
		"x.onerror=()=>res(t('connection lost'));x.send(f)})}"
		"async function upload(fs){for(const f of fs){"
		"if(names.includes(f.name)&&!confirm(t('\"{0}\" already exists: replace it?',f.name)))continue;"
		"const e=await send(f,B+encodeURIComponent(f.name),'PUT');"
		"if(e){$('pg').hidden=true;msg(f.name+': '+e,1);return}}location.reload()}"
		"$('fi').onchange=e=>upload(e.target.files);"
		"const dz=$('dz');document.ondragover=e=>{e.preventDefault();dz.className='on'};"
		"document.ondragleave=e=>{if(!e.relatedTarget)dz.className=''};"
		"document.ondrop=e=>{e.preventDefault();dz.className='';if(e.dataTransfer.files.length)upload(e.dataTransfer.files)};"
		"document.querySelectorAll('button[data-n]').forEach(b=>b.onclick=()=>{const n=b.dataset.n;"
		"if(!confirm(b.dataset.d?t('Delete the folder \"{0}\" and everything in it?',n):t('Delete \"{0}\"?',n)))return;"
		"fetch(B+encodeURIComponent(n),{method:'DELETE'}).then(r=>r.ok?location.reload():r.text().then(s=>msg(n+': '+t(s.trim()),1)))"
		".catch(()=>msg(t('connection lost'),1))});"
		"const fw=$('fw');if(fw)fw.onchange=async()=>{const f=fw.files[0];if(!f)return;"
		"if(!confirm(t('Update the firmware with \"{0}\"?',f.name)))return;$('fm').textContent=t('Sending...');"
		"const e=await send(f,'/_update','POST');$('pg').hidden=true;msg('');"
		"$('fm').textContent=e?t('Not updated: {0}',e):t('Updated. The SD-WIFI restarts: reload the page in 30 seconds.')}"
		"</script></body></html>"));
}




// ------------------------
void ESPWebDAV::handlePut(ResourceType resource)	{
// ------------------------
	DBG_PRINTLN("Processing Put");

	// does URI refer to a directory
	if(resource == RESOURCE_DIR)
		return handleNotFound();

	sendHeader("Allow", ALLOW_ALL);
	size_t contentLen = contentLengthHeader.toInt();
	SdFile nFile;
	long tStart = millis();

	if(contentLen == 0) {
		// empty file (also empties an existing one)
		if(!nFile.open(path.c_str(), O_CREAT | O_WRITE | O_TRUNC))
			return handleWriteError("Unable to create a new file", &nFile);
	}
	else {
		// buffer size is critical *don't change*
		const size_t WRITE_BLOCK_CONST = 512;
		uint8_t buf[WRITE_BLOCK_CONST];
		size_t numRemaining = contentLen;

		// delete old file
		if(resource == RESOURCE_FILE)
			sd.remove(path.c_str());

		// high speed raw write into a contiguous file
		size_t contBlocks = (contentLen + WRITE_BLOCK_CONST - 1) / WRITE_BLOCK_CONST;
		uint32_t bgnBlock, endBlock;
		bool contiguous = nFile.createContiguous(sd.vwd(), path.c_str(), contBlocks * WRITE_BLOCK_CONST)
			&& nFile.contiguousRange(&bgnBlock, &endBlock)
			&& sd.card()->writeStart(bgnBlock, contBlocks);

		if(contiguous) {
			while(numRemaining > 0)	{
				size_t numToRead = (numRemaining > WRITE_BLOCK_CONST) ? WRITE_BLOCK_CONST : numRemaining;
				// a block is written only when complete: a short read means timeout or disconnection
				if(readFully(buf, numToRead) != numToRead)
					break;
				if(numToRead < WRITE_BLOCK_CONST)
					memset(buf + numToRead, 0, WRITE_BLOCK_CONST - numToRead);
				if (!sd.card()->writeData(buf)) {
					sd.card()->writeStop();
					return handleWriteError("Write data failed", &nFile);
				}
				numRemaining -= numToRead;
			}

			// stop writing operation
			if (!sd.card()->writeStop())
				return handleWriteError("Unable to stop writing contiguous range", &nFile);
		}
		else {
			// no contiguous free space (fragmented card): ordinary, slower write
			DBG_PRINTLN("No contiguous space, normal write");
			nFile.close();
			sd.remove(path.c_str());
			if(!nFile.open(path.c_str(), O_CREAT | O_WRITE | O_TRUNC))
				return handleWriteError("Unable to create a new file", &nFile);
			while(numRemaining > 0) {
				size_t numToRead = (numRemaining > WRITE_BLOCK_CONST) ? WRITE_BLOCK_CONST : numRemaining;
				if(readFully(buf, numToRead) != numToRead)
					break;
				if(nFile.write(buf, numToRead) != (int)numToRead)
					return handleWriteError("Write data failed (card full?)", &nFile);
				numRemaining -= numToRead;
			}
		}

		// detect timeout condition
		if(numRemaining)
			return handleWriteError("Timed out waiting for data", &nFile);

		// truncate the file to right length
		if(contiguous && !nFile.truncate(contentLen))
			return handleWriteError("Unable to truncate the file", &nFile);

		DBG_PRINT("File "); DBG_PRINT(contentLen); DBG_PRINT(" bytes stored in: "); DBG_PRINT((millis() - tStart)/1000); DBG_PRINTLN(" sec");
	}

	cardChanged();

	// everything on the card before answering
	if(!nFile.close())
		return handleWriteError("Unable to close the file", &nFile);

	if(resource == RESOURCE_NONE)
		send("201 Created", NULL, "");
	else
		send("200 OK", NULL, "");
}




// ------------------------
void ESPWebDAV::handleWriteError(String message, FatFile *wFile)	{
// ------------------------
	// close this file
	wFile->close();
	// delete the wrile being written
	sd.remove(path.c_str());
	// send error
	send("500 Internal Server Error", "text/plain", message);
	DBG_PRINTLN(message);
}


// ------------------------
void ESPWebDAV::handleDirectoryCreate(ResourceType resource)	{
// ------------------------
	DBG_PRINTLN("Processing MKCOL");

	// something with that name already exists
	if(resource != RESOURCE_NONE) {
		send("405 Method Not Allowed", "text/plain", "Already exists");
		return;
	}

	// create directory
	if (!sd.mkdir(path.c_str(), true)) {
		// send error
		send("500 Internal Server Error", "text/plain", "Unable to create directory");
		DBG_PRINTLN("Unable to create directory");
		return;
	}

	DBG_PRINT(uri);	DBG_PRINTLN(" directory created");
	sendHeader("Allow", ALLOW_ALL);
	send("201 Created", NULL, "");
}



// ------------------------
// Destination header → path on the card (decoded, without the trailing '/')
bool ESPWebDAV::destinationPath(String &dest)	{
// ------------------------
	if(destinationHeader.length() == 0)
		return false;
	dest = urlDecode(urlToUri(destinationHeader));
	if(!dest.startsWith("/"))
		return false;
	if(dest.length() > 1 && dest.endsWith("/"))
		dest.remove(dest.length() - 1);
	return true;
}

// ------------------------
// Checks shared by MOVE and COPY; replaces an existing destination if allowed.
// Sends the error reply itself and returns false when the operation must not go on.
bool ESPWebDAV::checkDestination(const String &dest, bool &existed)	{
// ------------------------
	existed = false;
	// FAT ignores case: compare in lower case
	String s = path; s.toLowerCase();
	String d = dest; d.toLowerCase();
	if(path == "/" || dest == "/" || d == s || d.startsWith(s + "/")) {
		send("403 Forbidden", "text/plain", "Invalid destination");
		return false;
	}
	if(sd.exists(dest.c_str())) {
		existed = true;
		if(overwriteHeader.equalsIgnoreCase("F")) {
			send("412 Precondition Failed", "text/plain", "Destination exists");
			return false;
		}
		if(!removeAny(dest)) {
			send("500 Internal Server Error", "text/plain", "Unable to replace the destination");
			return false;
		}
	}
	return true;
}

// ------------------------
// Delete a file, or a folder with everything inside
bool ESPWebDAV::removeAny(const String &p)	{
// ------------------------
	FatFile f;
	if(!f.open(sd.vwd(), p.c_str(), O_READ))
		return false;
	if(f.isDir())
		return f.rmRfStar();
	f.close();
	return sd.remove(p.c_str());
}

// ------------------------
bool ESPWebDAV::copyFile(const String &src, const String &dst)	{
// ------------------------
	static uint8_t buf[512];
	SdFile in, out;
	if(!in.open(src.c_str(), O_READ))
		return false;
	if(!out.open(dst.c_str(), O_CREAT | O_WRITE | O_TRUNC)) {
		in.close();
		return false;
	}
	bool ok = true;
	int n;
	while((n = in.read(buf, sizeof(buf))) > 0) {
		if(out.write(buf, n) != n) { ok = false; break; }
		yield();
	}
	if(n < 0) ok = false;
	in.close();
	if(!out.close()) ok = false;
	if(!ok) sd.remove(dst.c_str());
	return ok;
}

// ------------------------
// Copy a folder; with recurse = false only the empty folder (Depth: 0)
bool ESPWebDAV::copyDir(const String &src, const String &dst, bool recurse)	{
// ------------------------
	static char name[255];	// static: it is copied into a String before recursing
	if(!sd.mkdir(dst.c_str(), true))
		return false;
	if(!recurse)
		return true;
	FatFile dir, f;
	if(!dir.open(sd.vwd(), src.c_str(), O_READ))
		return false;
	bool ok = true;
	while(ok && f.openNext(&dir, O_READ)) {
		f.getName(name, sizeof(name));
		String n(name);
		bool isDir = f.isDir();
		f.close();
		String s = src + "/" + n;
		String d = dst + "/" + n;
		ok = isDir ? copyDir(s, d, true) : copyFile(s, d);
	}
	dir.close();
	return ok;
}

// ------------------------
void ESPWebDAV::handleMove(ResourceType resource)	{
// ------------------------
	DBG_PRINTLN("Processing MOVE");

	// does URI refer to anything
	if(resource == RESOURCE_NONE)
		return handleNotFound();

	String dest;
	if(!destinationPath(dest)) {
		send("400 Bad Request", "text/plain", "Missing or invalid Destination");
		return;
	}

	DBG_PRINT("Move destination: "); DBG_PRINTLN(dest);

	bool existed;
	if(!checkDestination(dest, existed))
		return;

	// move file or directory
	if ( !sd.rename(path.c_str(), dest.c_str())	) {
		// send error
		send("500 Internal Server Error", "text/plain", "Unable to move");
		DBG_PRINTLN("Unable to move file/directory");
		return;
	}

	DBG_PRINTLN("Move successful");
	sendHeader("Allow", ALLOW_ALL);
	send(existed ? "204 No Content" : "201 Created", NULL, "");
}



// ------------------------
void ESPWebDAV::handleCopy(ResourceType resource)	{
// ------------------------
	DBG_PRINTLN("Processing COPY");

	if(resource == RESOURCE_NONE)
		return handleNotFound();

	String dest;
	if(!destinationPath(dest)) {
		send("400 Bad Request", "text/plain", "Missing or invalid Destination");
		return;
	}

	DBG_PRINT("Copy destination: "); DBG_PRINTLN(dest);

	bool existed;
	if(!checkDestination(dest, existed))
		return;

	bool ok;
	cardChanged();
	if(resource == RESOURCE_FILE)
		ok = copyFile(path, dest);
	else
		ok = copyDir(path, dest, !depthHeader.equals("0"));

	if(!ok) {
		send("500 Internal Server Error", "text/plain", "Unable to copy (card full?)");
		DBG_PRINTLN("Unable to copy");
		return;
	}

	DBG_PRINTLN("Copy successful");
	sendHeader("Allow", ALLOW_ALL);
	send(existed ? "204 No Content" : "201 Created", NULL, "");
}




// ------------------------
void ESPWebDAV::handleDelete(ResourceType resource)	{
// ------------------------
	DBG_PRINTLN("Processing DELETE");

	// does URI refer to anything
	if(resource == RESOURCE_NONE)
		return handleNotFound();

	// never the whole card
	if(path == "/") {
		send("403 Forbidden", "text/plain", "The root cannot be deleted");
		return;
	}

	// a file, or a folder with everything inside
	cardChanged();
	if(!removeAny(path))	{
		// send error
		send("500 Internal Server Error", "text/plain", "Unable to delete");
		DBG_PRINTLN("Unable to delete file/directory");
		return;
	}

	DBG_PRINTLN("Delete successful");
	sendHeader("Allow", ALLOW_ALL);
	send("200 OK", NULL, "");
}


// ------------------------
// Free space: the FAT is counted with a multi-block read, yielding to the WiFi
// (SdFat's freeClusterCount() would trip the watchdog on a big card). Kept until
// the card changes (our writes, the printer, 10 minutes).
void ESPWebDAV::handleSpace()	{
// ------------------------
	uint32_t ext = sdcontrol.externalCount();
	if(!_freeValid || ext != _freeExt || millis() - _freeAt > 600000UL) {
		unsigned long t0 = millis();
		FatVolume *v = sd.vol();
		uint32_t clusters = v->clusterCount();
		uint32_t bpc = v->blocksPerCluster();
		uint32_t freeCl = 0;
		if(v->fatType() == 32 || v->fatType() == 16) {
			static uint8_t blk[512];
			uint8_t size = v->fatType() == 32 ? 4 : 2;
			uint32_t entries = clusters + 2;			// clusters are numbered from 2
			uint32_t perBlock = 512 / size;
			uint32_t blocks = (entries + perBlock - 1) / perBlock;
			uint32_t n = 0;
			if(!sd.card()->readStart(v->fatStartBlock()))
				goto FAIL;
			for(uint32_t b = 0; b < blocks; b++) {
				if(!sd.card()->readData(blk)) {
					sd.card()->readStop();
					goto FAIL;
				}
				for(uint32_t i = 0; i < perBlock && n < entries; i++, n++) {
					if(n < 2) continue;
					uint32_t e = size == 4 ? ((uint32_t)blk[4*i] | (uint32_t)blk[4*i+1] << 8 | (uint32_t)blk[4*i+2] << 16 | (uint32_t)(blk[4*i+3] & 0x0F) << 24)
						: ((uint32_t)blk[2*i] | (uint32_t)blk[2*i+1] << 8);
					if(e == 0) freeCl++;
				}
				if((b & 15) == 0) yield();
			}
			sd.card()->readStop();
		}
		else {
			int32_t fc = v->freeClusterCount();	// FAT12: tiny card, fast
			if(fc < 0) goto FAIL;
			freeCl = fc;
		}
		_freeMB = (uint32_t)((uint64_t)freeCl * bpc / 2048);
		_totalMB = (uint32_t)((uint64_t)clusters * bpc / 2048);
		_freeValid = true;
		_freeExt = ext;
		_freeAt = millis();
		DBG_PRINT("Free space: "); DBG_PRINT(_freeMB); DBG_PRINT(" MB, counted in "); DBG_PRINT(millis() - t0); DBG_PRINTLN(" ms");
	}
	{
		char buf[48];
		snprintf(buf, sizeof(buf), "{\"free\":%u,\"total\":%u}", (unsigned)_freeMB, (unsigned)_totalMB);
		sendHeader("Cache-Control", "no-store");
		send("200 OK", "application/json", buf);
	}
	return;

	FAIL:
	send("500 Internal Server Error", "text/plain", "Card read error");
}


// ------------------------
// Firmware update from the page: POST /_update with the .bin as body.
// Nothing runs in the background: this costs nothing until it is used. The image must
// start like an ESP8266 firmware and contain FW_MARK, otherwise its last piece is not
// written and the Updater discards it (the running firmware stays).
void ESPWebDAV::handleUpdate()	{
// ------------------------
	size_t len = contentLengthHeader.toInt();
	// on a refusal the rest of the body is read anyway: closing with unread data
	// resets the connection and the browser would not see the message
	if(!_busReady) {
		discardBody(len);
		send("503 Service Unavailable", "text/plain; charset=utf-8", "The printer is using the SD card: update when it is idle");
		return;
	}
	if(len == 0) {
		send("400 Bad Request", "text/plain; charset=utf-8", "Empty file");
		return;
	}
	if(!Update.begin(len)) {
		Update.printError(Serial);
		discardBody(len);
		send("500 Internal Server Error", "text/plain; charset=utf-8", "File too large for this board");
		return;
	}
	DBG_PRINT("Firmware update, bytes: "); DBG_PRINTLN(len);

	static uint8_t buf[1024];
	const size_t markLen = sizeof(FW_MARK) - 1;
	size_t matched = 0;
	bool marked = false;
	size_t done = 0, consumed = 0;
	const char *error = NULL;
	while(done < len) {
		size_t want = len - done > sizeof(buf) ? sizeof(buf) : len - done;
		size_t n = readFully(buf, want);
		consumed += n;
		if(n != want) { error = "Transfer interrupted"; break; }
		if(done == 0 && buf[0] != 0xE9) { error = "Not an ESP8266 firmware"; break; }
		for(size_t i = 0; i < n && !marked; i++) {
			char c = buf[i];
			if(c == (char)pgm_read_byte(FW_MARK + matched)) {
				if(++matched == markLen) marked = true;
			}
			else
				matched = (c == (char)pgm_read_byte(FW_MARK)) ? 1 : 0;
		}
		if(done + n == len && !marked) { error = "Not an SD-WIFI firmware (marker missing)"; break; }
		if(Update.write(buf, n) != n) { error = "Flash write error"; break; }
		done += n;
	}
	if(error) {
		Update.end();			// incomplete: discarded, the current firmware stays
		DBG_PRINTLN(error);
		if(consumed < len && strcmp(error, "Transfer interrupted") != 0)
			discardBody(len - consumed);
		send("400 Bad Request", "text/plain; charset=utf-8", error);
		return;
	}
	if(!Update.end()) {
		Update.printError(Serial);
		send("500 Internal Server Error", "text/plain; charset=utf-8", "Update failed");
		return;
	}
	DBG_PRINTLN("Firmware update OK");
	send("200 OK", "text/plain; charset=utf-8", "Updated");
	_restart = true;
}

ESPWebDAV dav;

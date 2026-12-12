#include "ESPWebDAV.h"

// Sections are copied from ESP8266Webserver

// ------------------------
String ESPWebDAV::getMimeType(String path) {
// ------------------------
	if(path.endsWith(".html")) return "text/html";
	else if(path.endsWith(".htm")) return "text/html";
	else if(path.endsWith(".css")) return "text/css";
	else if(path.endsWith(".txt")) return "text/plain";
	else if(path.endsWith(".js")) return "application/javascript";
	else if(path.endsWith(".json")) return "application/json";
	else if(path.endsWith(".png")) return "image/png";
	else if(path.endsWith(".gif")) return "image/gif";
	else if(path.endsWith(".jpg")) return "image/jpeg";
	else if(path.endsWith(".ico")) return "image/x-icon";
	else if(path.endsWith(".svg")) return "image/svg+xml";
	else if(path.endsWith(".ttf")) return "application/x-font-ttf";
	else if(path.endsWith(".otf")) return "application/x-font-opentype";
	else if(path.endsWith(".woff")) return "application/font-woff";
	else if(path.endsWith(".woff2")) return "application/font-woff2";
	else if(path.endsWith(".eot")) return "application/vnd.ms-fontobject";
	else if(path.endsWith(".sfnt")) return "application/font-sfnt";
	else if(path.endsWith(".xml")) return "text/xml";
	else if(path.endsWith(".pdf")) return "application/pdf";
	else if(path.endsWith(".zip")) return "application/zip";
	else if(path.endsWith(".gz")) return "application/x-gzip";
	else if(path.endsWith(".appcache")) return "text/cache-manifest";

	return "application/octet-stream";
}




// ------------------------
// Percent-decoding of a path ('+' stays '+': it means a space only in HTML forms)
String ESPWebDAV::urlDecode(const String& text)	{
// ------------------------
	String decoded = "";
	unsigned int len = text.length();
	unsigned int i = 0;
	while (i < len)	{
		char c = text.charAt(i++);
		if (c == '%' && i + 1 < len && isxdigit(text.charAt(i)) && isxdigit(text.charAt(i + 1)))	{
			char hex[3] = { text.charAt(i), text.charAt(i + 1), 0 };
			c = (char) strtol(hex, NULL, 16);
			i += 2;
		}
		decoded += c;
	}
	return decoded;
}

// ------------------------
// Percent-encoding of a path for hrefs: everything except letters, digits, - _ . ~ /
String ESPWebDAV::urlEncodePath(const String& text)	{
// ------------------------
	static const char hex[] = "0123456789ABCDEF";
	String out;
	out.reserve(text.length() + 8);
	for (unsigned int i = 0; i < text.length(); i++) {
		uint8_t c = text.charAt(i);
		if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || c == '/')
			out += (char) c;
		else {
			out += '%';
			out += hex[c >> 4];
			out += hex[c & 15];
		}
	}
	return out;
}

// ------------------------
String ESPWebDAV::htmlEscape(const String& text)	{
// ------------------------
	String out;
	out.reserve(text.length() + 8);
	for (unsigned int i = 0; i < text.length(); i++) {
		char c = text.charAt(i);
		if (c == '&') out += F("&amp;");
		else if (c == '<') out += F("&lt;");
		else if (c == '>') out += F("&gt;");
		else if (c == '"') out += F("&quot;");
		else out += c;
	}
	return out;
}



// ------------------------
// "http(s)://host/path" → "/path"; a path is returned unchanged
String ESPWebDAV::urlToUri(String url)	{
// ------------------------
	int scheme = url.indexOf("://");
	if(scheme > 0 && scheme < 8)	{
		int uriStart = url.indexOf('/', scheme + 3);
		if(uriStart < 0) return "/";
		return url.substring(uriStart);
	}
	return url;
}



// ------------------------
bool ESPWebDAV::isClientWaiting() {
// ------------------------
	return server && server->hasClient();
}




// ------------------------
void ESPWebDAV::handleClient(const String& reason, bool busReady) {
// ------------------------
	_busReady = busReady;
	processClient(&ESPWebDAV::handleRequest, reason);
}



// ------------------------
void ESPWebDAV::rejectClient(String rejectMessage) {
// ------------------------
	processClient(&ESPWebDAV::handleReject, rejectMessage);
}



// ------------------------
void ESPWebDAV::processClient(THandlerFunction handler, String message) {
// ------------------------
	// Check if a client has connected
	client = server->available();
	if(!client)
		return;

	// Wait until the client sends some data, but not forever: a client that connects
	// and stays silent (port scanner, phone going to sleep) used to freeze the server
	unsigned long t0 = millis();
	while(!client.available())	{
		if(!client.connected() || millis() - t0 > HTTP_FIRST_BYTE_WAIT) {
			client.stop();
			return;
		}
		delay(1);
	}
	
	// reset all variables
	_chunked = false;
	_responseHeaders = String();
	_contentLength = CONTENT_LENGTH_NOT_SET;
	method = String();
	uri = String();
	path = String();
	contentLengthHeader = String();
	depthHeader = String();
	hostHeader = String();
	destinationHeader = String();
	overwriteHeader = String();
	expectHeader = String();

	// extract uri, headers etc
	if(parseRequest())	{
		// the client waits for this before sending a body (curl, some WebDAV clients)
		if(expectHeader.equalsIgnoreCase("100-continue"))
			client.print(F("HTTP/1.1 100 Continue\r\n\r\n"));
		// invoke the handler
		(this->*handler)(message);
	}
		
	// finalize the response
	if(_chunked)
		sendContent("");

	// send all data before closing connection
	client.flush();
	// close the connection
	client.stop();
	_lastUse = millis();
}



// ------------------------
// One line of the request, without CR/LF; at most HTTP_MAX_LINE characters are kept
String ESPWebDAV::readLine() {
// ------------------------
	String line;
	unsigned long last = millis();
	while(millis() - last < 2000)	{
		int c = client.read();
		if(c < 0) {
			if(!client.connected() && !client.available()) break;
			delay(1);
			continue;
		}
		last = millis();
		if(c == '\n') break;
		if(c == '\r') continue;
		if(line.length() < HTTP_MAX_LINE) line += (char) c;
	}
	return line;
}



// ------------------------
bool ESPWebDAV::parseRequest() {
// ------------------------
	// First line of HTTP request looks like "GET /path HTTP/1.1"
	String req = readLine();
	
	// Retrieve the "/path" part by finding the spaces
	int addr_start = req.indexOf(' ');
	int addr_end = req.indexOf(' ', addr_start + 1);
	if (addr_start == -1 || addr_end == -1) {
		return false;
	}

	method = req.substring(0, addr_start);
	String target = urlToUri(req.substring(addr_start + 1, addr_end));
	int query = target.indexOf('?');
	if(query >= 0) target.remove(query);
	uri = urlDecode(target);
	if(!uri.startsWith("/"))
		return false;
	path = uri;
	if(path.length() > 1 && path.endsWith("/"))
		path.remove(path.length() - 1);
	
	// parse and finish all headers
	for(int n = 0; n < 64; n++) {
		req = readLine();
		if(req == "") 
			// no more headers
			break;
			
		int headerDiv = req.indexOf(':');
		if (headerDiv == -1)
			continue;
		
		String headerName = req.substring(0, headerDiv);
		String headerValue = req.substring(headerDiv + 1);
		headerValue.trim();
		
		if(headerName.equalsIgnoreCase("Host"))
			hostHeader = headerValue;
		else if(headerName.equalsIgnoreCase("Depth"))
			depthHeader = headerValue;
		else if(headerName.equalsIgnoreCase("Content-Length"))
			contentLengthHeader = headerValue;
		else if(headerName.equalsIgnoreCase("Destination"))
			destinationHeader = headerValue;
		else if(headerName.equalsIgnoreCase("Overwrite"))
			overwriteHeader = headerValue;
		else if(headerName.equalsIgnoreCase("Expect"))
			expectHeader = headerValue;
	}
	
	return true;
}




// ------------------------
void ESPWebDAV::sendHeader(const String& name, const String& value, bool first) {
// ------------------------
	String headerLine = name + ": " + value + "\r\n";

	if (first)
		_responseHeaders = headerLine + _responseHeaders;
	else
		_responseHeaders += headerLine;
}



// ------------------------
void ESPWebDAV::send(String code, const char* content_type, const String& content) {
// ------------------------
	String header;
	_prepareHeader(header, code, content_type, content.length());

	client.write(header.c_str(), header.length());
	if(content.length())
		sendContent(content);
}



// ------------------------
void ESPWebDAV::_prepareHeader(String& response, String code, const char* content_type, size_t contentLength) {
// ------------------------
	response = "HTTP/1.1 " + code + "\r\n";

	if(content_type)
		sendHeader("Content-Type", content_type, true);
	
	if(_contentLength == CONTENT_LENGTH_NOT_SET)
		sendHeader("Content-Length", String(contentLength));
	else if(_contentLength != CONTENT_LENGTH_UNKNOWN)
		sendHeader("Content-Length", String(_contentLength));
	else if(_contentLength == CONTENT_LENGTH_UNKNOWN) {
		_chunked = true;
		sendHeader("Accept-Ranges","none");
		sendHeader("Transfer-Encoding","chunked");
	}
	sendHeader("Connection", "close");

	response += _responseHeaders;
	response += "\r\n";
}



// ------------------------
void ESPWebDAV::sendContent(const String& content) {
// ------------------------
	const char * footer = "\r\n";
	size_t size = content.length();
	
	if(_chunked) {
		char * chunkSize = (char *) malloc(11);
		if(chunkSize) {
			sprintf(chunkSize, "%x%s", size, footer);
			client.write(chunkSize, strlen(chunkSize));
			free(chunkSize);
		}
	}
	
	client.write(content.c_str(), size);
	
	if(_chunked) {
		client.write(footer, 2);
		if (size == 0) {
			_chunked = false;
		}
	}
}



// ------------------------
void ESPWebDAV::sendContent_P(PGM_P content) {
// ------------------------
	const char * footer = "\r\n";
	size_t size = strlen_P(content);
	
	if(_chunked) {
		char * chunkSize = (char *) malloc(11);
		if(chunkSize) {
			sprintf(chunkSize, "%x%s", size, footer);
			client.write(chunkSize, strlen(chunkSize));
			free(chunkSize);
		}
	}
	
	client.write_P(content, size);
	
	if(_chunked) {
		client.write(footer, 2);
		if (size == 0) {
			_chunked = false;
		}
	}
}



// ------------------------
void ESPWebDAV::setContentLength(size_t len)	{
// ------------------------
	_contentLength = len;
}


// ------------------------
// Read exactly numToRead bytes of the body; less only if the client goes away or
// sends nothing for HTTP_MAX_POST_WAIT ms
size_t ESPWebDAV::readFully(uint8_t *buf, size_t numToRead) {
// ------------------------
	size_t got = 0;
	unsigned long last = millis();
	while(got < numToRead)	{
		int avail = client.available();
		if(avail > 0) {
			size_t want = numToRead - got;
			if((size_t) avail < want) want = avail;
			int n = client.read(buf + got, want);
			if(n > 0) {
				got += n;
				last = millis();
			}
		}
		else {
			if(!client.connected() || millis() - last > HTTP_MAX_POST_WAIT) break;
			delay(1);
		}
	}
	return got;
}


// ------------------------
// Read and throw away a body we do not use
void ESPWebDAV::discardBody(size_t numToDiscard) {
// ------------------------
	uint8_t buf[128];
	while(numToDiscard > 0) {
		size_t n = numToDiscard > sizeof(buf) ? sizeof(buf) : numToDiscard;
		if(readFully(buf, n) != n) break;
		numToDiscard -= n;
	}
}

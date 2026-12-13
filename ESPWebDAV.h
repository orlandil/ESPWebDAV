#ifndef _ESPWEBDAV_H_
#define _ESPWEBDAV_H_

#include <ESP8266WiFi.h>
#include <SdFat.h>

// SdFat 1.x turns F() into a plain string on the ESP8266 (SysCall.h: #undef F), which
// puts every F("...") text in RAM: restore the core's definition (text read from flash)
#undef F
#define F(string_literal) (FPSTR(PSTR(string_literal)))

#define DEBUG

#ifdef DEBUG
	#define DBG_PRINT(...) 		{ Serial.print(__VA_ARGS__); }
	#define DBG_PRINTLN(...) 	{ Serial.println(__VA_ARGS__); }
#else
	#define DBG_PRINT(...) 		{}
	#define DBG_PRINTLN(...) 	{}
#endif

// constants for WebServer
#define CONTENT_LENGTH_UNKNOWN ((size_t) -1)
#define CONTENT_LENGTH_NOT_SET ((size_t) -2)
#define HTTP_MAX_POST_WAIT 		5000	// ms without new body data before giving up
#define HTTP_FIRST_BYTE_WAIT	3000	// ms for a new client to start talking
#define HTTP_MAX_LINE			1024	// longest request/header line accepted
#define SD_REMOUNT_IDLE_MS		5000	// remount the card if unused this long (swapped, used by the card reader)

enum ResourceType { RESOURCE_NONE, RESOURCE_FILE, RESOURCE_DIR };
enum DepthType { DEPTH_NONE, DEPTH_CHILD, DEPTH_ALL };


class ESPWebDAV	{
public:
	void configureSD(int chipSelectPin, SPISettings spiSettings);
	void begin(int serverPort);
	bool started() { return server != NULL; }
	// Mount the card if needed (first time, after the other master used it, after a pause).
	// The caller must own the SPI bus.
	bool mountSD();
	// why the last mount failed (card error code, line test), empty if it worked
	const String& mountError() { return _mountError; }
	SdFat& fs() { return sd; }
	bool isClientWaiting();
	// Serve one client. reason = why the card cannot be used now (empty = it can);
	// busReady = the printer is not using the card (a firmware update is allowed)
	void handleClient(const String& reason, bool busReady);
	void rejectClient(String rejectMessage);
	// a firmware update has been written: restart after releasing the bus
	bool restartRequested() { return _restart; }
	
protected:
	typedef void (ESPWebDAV::*THandlerFunction)(String);
	
	void processClient(THandlerFunction handler, String message);
	void handleNotFound();
	void handleReject(String rejectMessage);
	void handleRequest(String blank);
	void handleOptions(ResourceType resource);
	void handleLock(ResourceType resource);
	void handleUnlock(ResourceType resource);
	void handlePropPatch(ResourceType resource);
	void handleProp(ResourceType resource);
	void sendPropResponse(boolean recursing, FatFile *curFile);
	void handleGet(ResourceType resource, bool isGet);
	void handleDirPage(bool isGet);
	void handlePut(ResourceType resource);
	void handleWriteError(String message, FatFile *wFile);
	void handleDirectoryCreate(ResourceType resource);
	void handleMove(ResourceType resource);
	void handleCopy(ResourceType resource);
	void handleDelete(ResourceType resource);
	void handleUpdate();
	void handleSpace();
	void cardChanged() { _freeValid = false; }

	// helpers for MOVE/COPY/DELETE
	bool destinationPath(String &dest);
	bool checkDestination(const String &dest, bool &existed);
	bool removeAny(const String &p);
	bool copyFile(const String &src, const String &dst);
	bool copyDir(const String &src, const String &dst, bool recurse);

	// Sections are copied from ESP8266Webserver
	String getMimeType(String path);
	String urlDecode(const String& text);
	String urlEncodePath(const String& text);
	String htmlEscape(const String& text);
	String urlToUri(String url);
	String readLine();
	bool parseRequest();
	void sendHeader(const String& name, const String& value, bool first = false);
	void send(String code, const char* content_type, const String& content);
	void _prepareHeader(String& response, String code, const char* content_type, size_t contentLength);
	void sendContent(const String& content);
	void sendContent_P(PGM_P content);
	void setContentLength(size_t len);
	size_t readFully(uint8_t *buf, size_t numToRead);
	void discardBody(size_t numToDiscard);
	
	
	// variables pertaining to current most HTTP request being serviced
	WiFiServer *server = NULL;
	SdFat sd;
	int _cs = -1;
	SPISettings _spi;
	bool _mounted = false;
	bool _mountFailLogged = false;
	String _mountError;
	uint32_t _mountExt = 0;
	unsigned long _lastUse = 0;
	bool _busReady = true;
	bool _restart = false;
	// free space is slow to compute (the whole FAT is read): kept until the card changes
	bool _freeValid = false;
	uint32_t _freeExt = 0;
	unsigned long _freeAt = 0;
	uint32_t _freeMB = 0, _totalMB = 0;

	WiFiClient 	client;
	String 		method;
	String 		uri;		// decoded request path, as sent (used in replies)
	String 		path;		// same without the trailing '/' (used on the card)
	String 		contentLengthHeader;
	String 		depthHeader;
	String 		hostHeader;
	String		destinationHeader;
	String		overwriteHeader;
	String		expectHeader;

	String 		_responseHeaders;
	bool		_chunked;
	int			_contentLength;
};

extern ESPWebDAV dav;


#endif

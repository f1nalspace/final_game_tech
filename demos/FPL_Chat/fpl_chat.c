/*
-------------------------------------------------------------------------------
Name:
	FPL-Demo | Chat

Description:
	A chat with a window, built on the FPL network API and final_ui.h.

	One instance hosts: it accepts the connections, takes part in the chat
	itself and passes every message on to everyone. Every other instance
	connects as a client. The network runs non-blocking inside the frame loop,
	one fplNetworkPoll() with a timeout of zero per frame, without any thread.

	The protocol is binary on purpose, so a stream without message boundaries
	has to be put back together: every frame is a 16-bit length in network
	byte order, one type byte and the payload.

	  Join     client -> host: the name; host -> clients: the name of who came
	  Leave    host -> clients: the name of who left
	  Text     client -> host: the text; host -> clients: name length, name, text
	  UserList host -> clients: user count (16-bit), then length and name per user

	Arguments start it without clicking, see --help. By default the host binds
	to 127.0.0.1 only, the address field opens it to other machines.

Requirements:
	- C99 Compiler
	- Final Platform Layer
	- Final Dynamic OpenGL
	- final_ui.h with the OpenGL 3.3 backend

Author:
	Torsten Spaete

Changelog:
	## 2026-12-17
	- Initial creation of this demo

License:
	Copyright (c) 2017-2026 Torsten Spaete
	MIT License (See LICENSE file)
-------------------------------------------------------------------------------
*/

#define FPL_IMPLEMENTATION
#define FPL_NO_VIDEO_VULKAN
#define FPL_NO_AUDIO
#include <final_platform_layer.h>

#define FGL_IMPLEMENTATION
#include <final_dynamic_opengl.h>

// Embedded font, so the demo needs no file beside it
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb/stb_truetype.h>
#include <final_fonts.h>

#define FUI_IMPLEMENTATION
#include <final_ui.h>

#define FUI_STBTT_IMPLEMENTATION
#include <fui_font_stbtt.h>

#define FUI_GL3_IMPLEMENTATION
#include <fui_backend_gl3.h>

#define FUI_INPUT_FPL_IMPLEMENTATION
#include <fui_input_fpl.h>

#define FUI_THEME_FPL_IMPLEMENTATION
#include <fui_theme_fpl.h>

#include <stdarg.h> // va_list

// Window and font
#define CHAT_WINDOW_WIDTH 1100
#define CHAT_WINDOW_HEIGHT 700
#define CHAT_GL_MAJOR_VERSION 3
#define CHAT_GL_MINOR_VERSION 3
#define CHAT_FONT_PIXEL_HEIGHT 30.0f
#define CHAT_FONT_ATLAS_SIDE 512u

// Protocol limits
#define CHAT_DEFAULT_PORT 7778
#define CHAT_DEFAULT_ADDRESS "127.0.0.1"
#define CHAT_NAME_CAPACITY 32
#define CHAT_TEXT_CAPACITY 400
#define CHAT_MAX_PAYLOAD_SIZE 1024
#define CHAT_LENGTH_FIELD_SIZE 2
#define CHAT_TYPE_FIELD_SIZE 1
#define CHAT_MAX_FRAME_SIZE (CHAT_LENGTH_FIELD_SIZE + CHAT_TYPE_FIELD_SIZE + CHAT_MAX_PAYLOAD_SIZE)

// Connections
#define CHAT_MAX_PEERS 32
#define CHAT_MAX_USERS (CHAT_MAX_PEERS + 1)
#define CHAT_RECEIVE_BUFFER_SIZE (CHAT_MAX_FRAME_SIZE * 4)
#define CHAT_SEND_BUFFER_SIZE (CHAT_MAX_FRAME_SIZE * 16)

// Message log
#define CHAT_LOG_LINE_COUNT 512
#define CHAT_LOG_LINE_CAPACITY 512
#define CHAT_ADDRESS_CAPACITY 128
#define CHAT_STATUS_CAPACITY 256

// Fixed widths of the connection bar, the rest of the layout follows the theme
static const float chatRoleWidth = 90.0f;
static const float chatCaptionWidth = 80.0f;
static const float chatAddressWidth = 220.0f;
static const float chatPortWidth = 110.0f;
static const float chatNameWidth = 180.0f;
static const float chatButtonWidth = 110.0f;
static const float chatUserPanelWidth = 240.0f;
static const float chatRowPadding = 10.0f;
// Lines a wheel notch scrolls in the message view
static const float chatWheelLines = 3.0f;
// Range of the port field
static const int32_t chatPortMin = 1;
static const int32_t chatPortMax = 65535;
static const int32_t chatPortStep = 1;
// Backlog zero is the default backlog of the system
static const uint32_t chatDefaultBacklog = 0;
// A poll with a timeout of zero only looks at the sockets, the frame loop never waits for the network
static const fplTimeoutValue chatPollTimeout = 0;
// Exit code for invalid arguments
static const int chatExitCodeArguments = 2;
// Exit code for a failed start
static const int chatExitCodeFailure = 1;

typedef enum ChatFrameType {
	ChatFrameType_Join = 1,
	ChatFrameType_Leave = 2,
	ChatFrameType_Text = 3,
	ChatFrameType_UserList = 4,
} ChatFrameType;

typedef enum ChatRole {
	ChatRole_Host = 0,
	ChatRole_Client = 1,
} ChatRole;

typedef enum ChatConnectionState {
	ChatConnectionState_Idle = 0,
	ChatConnectionState_Listening,
	ChatConnectionState_Connecting,
	ChatConnectionState_Connected,
} ChatConnectionState;

typedef enum ChatLogKind {
	ChatLogKind_Notice = 0,
	ChatLogKind_Message,
	ChatLogKind_OwnMessage,
	ChatLogKind_Error,
} ChatLogKind;

// One connection: a client on the host, the host on a client
typedef struct ChatPeer {
	fplNetworkSocket networkSocket;
	uint8_t receiveBuffer[CHAT_RECEIVE_BUFFER_SIZE];
	size_t receiveSize;
	uint8_t sendBuffer[CHAT_SEND_BUFFER_SIZE];
	size_t sendSize;
	char name[CHAT_NAME_CAPACITY];
	char endpointText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
	bool hasJoined;
	bool isUsed;
} ChatPeer;

typedef struct ChatLogLine {
	char text[CHAT_LOG_LINE_CAPACITY];
	ChatLogKind kind;
} ChatLogLine;

typedef struct ChatState {
	// The connection bar
	int32_t role;
	char addressText[CHAT_ADDRESS_CAPACITY];
	int32_t port;
	char name[CHAT_NAME_CAPACITY];
	// Network
	ChatConnectionState connectionState;
	fplNetworkSocket listenSocket;
	ChatPeer peers[CHAT_MAX_PEERS];
	fplNetworkPollEntry pollEntries[CHAT_MAX_PEERS + 1];
	fplNetworkResult lastResult;
	// The users on the right, the host keeps them itself, a client gets them from the host
	char users[CHAT_MAX_USERS][CHAT_NAME_CAPACITY];
	const char *userPointers[CHAT_MAX_USERS];
	int32_t userCount;
	int32_t selectedUser;
	// The message log, a ring of lines
	ChatLogLine logLines[CHAT_LOG_LINE_COUNT];
	uint32_t logCount;
	float logScrollLines;
	// Input
	char inputText[CHAT_TEXT_CAPACITY];
	char statusText[CHAT_STATUS_CAPACITY];
	// Automation through arguments
	const char *pendingSendText;
	fplTimestamp startTime;
	double quitAfterSeconds;
	bool startRequested;
	bool isRunning;
	// Light or dark after the desktop, or fixed with --theme
	fuiFplTheme theme;
} ChatState;

//
// Log
//

static void ChatLog(ChatState *state, const ChatLogKind kind, const char *format, ...) {
	uint32_t lineIndex = state->logCount % CHAT_LOG_LINE_COUNT;
	ChatLogLine *line = &state->logLines[lineIndex];
	va_list argList;
	va_start(argList, format);
	fplStringFormatArgs(line->text, sizeof(line->text), format, argList);
	va_end(argList);
	line->kind = kind;
	++state->logCount;
	// Mirrored to the console, which is what a test reads on a machine without a screen
	fplConsoleFormatOut("%s\n", line->text);
}

static void ChatSetStatus(ChatState *state, const char *format, ...) {
	va_list argList;
	va_start(argList, format);
	fplStringFormatArgs(state->statusText, sizeof(state->statusText), format, argList);
	va_end(argList);
}

// Copies network text into a terminated string, control characters become '?' so a line stays one line
static void ChatCopyText(const uint8_t *source, const size_t sourceSize, char *target, const size_t targetCapacity) {
	const uint8_t firstPrintable = 0x20;
	const uint8_t deleteCharacter = 0x7F;
	size_t copySize = fplMin(sourceSize, targetCapacity - 1);
	for (size_t byteIndex = 0; byteIndex < copySize; ++byteIndex) {
		uint8_t value = source[byteIndex];
		bool isControl = value < firstPrintable || value == deleteCharacter;
		target[byteIndex] = isControl ? '?' : (char)value;
	}
	target[copySize] = 0;
}

//
// Users
//

static void ChatClearUsers(ChatState *state) {
	state->userCount = 0;
	state->selectedUser = -1;
}

static void ChatAddUser(ChatState *state, const char *name) {
	if (state->userCount >= CHAT_MAX_USERS) {
		return;
	}
	char *target = state->users[state->userCount];
	fplCopyString(name, target, CHAT_NAME_CAPACITY);
	state->userPointers[state->userCount] = target;
	++state->userCount;
}

// The host knows every user: itself first, then the clients that have joined
static void ChatHostRebuildUsers(ChatState *state) {
	ChatClearUsers(state);
	ChatAddUser(state, state->name);
	for (uint32_t peerIndex = 0; peerIndex < CHAT_MAX_PEERS; ++peerIndex) {
		const ChatPeer *peer = &state->peers[peerIndex];
		if (peer->isUsed && peer->hasJoined) {
			ChatAddUser(state, peer->name);
		}
	}
}

//
// Frames
//

// Appends one frame to the send buffer of a peer, false when the peer does not read fast enough
static bool ChatQueueFrame(ChatPeer *peer, const ChatFrameType type, const void *payload, const size_t payloadSize) {
	size_t frameSize = CHAT_LENGTH_FIELD_SIZE + CHAT_TYPE_FIELD_SIZE + payloadSize;
	if (payloadSize > CHAT_MAX_PAYLOAD_SIZE || peer->sendSize + frameSize > sizeof(peer->sendBuffer)) {
		return(false);
	}
	// The length counts the type byte and the payload, in network byte order
	uint16_t length = (uint16_t)(CHAT_TYPE_FIELD_SIZE + payloadSize);
	uint16_t networkLength = fplNetworkHostToNetU16(length);
	uint8_t *frame = peer->sendBuffer + peer->sendSize;
	fplMemoryCopy(&networkLength, sizeof(networkLength), frame);
	frame[CHAT_LENGTH_FIELD_SIZE] = (uint8_t)type;
	if (payloadSize > 0) {
		fplMemoryCopy(payload, payloadSize, frame + CHAT_LENGTH_FIELD_SIZE + CHAT_TYPE_FIELD_SIZE);
	}
	peer->sendSize += frameSize;
	return(true);
}

// Sends as much as the non-blocking socket takes, the rest stays queued for the next frame
static fplNetworkResult ChatFlushPeer(ChatPeer *peer) {
	size_t offset = 0;
	fplNetworkResult result = fplNetworkResult_Success;
	while (offset < peer->sendSize) {
		size_t sentSize = 0;
		size_t remainingSize = peer->sendSize - offset;
		fplNetworkResult sendResult = fplNetworkSocketSend(&peer->networkSocket, peer->sendBuffer + offset, remainingSize, &sentSize);
		if (sendResult == fplNetworkResult_WouldBlock) {
			break;
		}
		if (sendResult != fplNetworkResult_Success) {
			result = sendResult;
			break;
		}
		offset += sentSize;
	}
	// Move what is left to the front, source and target may overlap
	size_t restSize = peer->sendSize - offset;
	for (size_t byteIndex = 0; byteIndex < restSize; ++byteIndex) {
		peer->sendBuffer[byteIndex] = peer->sendBuffer[offset + byteIndex];
	}
	peer->sendSize = restSize;
	return(result);
}

// Builds the Text payload the host sends: name length, name, text
static size_t ChatBuildTextPayload(const char *name, const char *text, uint8_t *outPayload) {
	size_t nameLength = fplGetStringLength(name);
	size_t textLength = fplGetStringLength(text);
	size_t maxTextLength = CHAT_MAX_PAYLOAD_SIZE - 1 - nameLength;
	textLength = fplMin(textLength, maxTextLength);
	outPayload[0] = (uint8_t)nameLength;
	fplMemoryCopy(name, nameLength, outPayload + 1);
	fplMemoryCopy(text, textLength, outPayload + 1 + nameLength);
	size_t result = 1 + nameLength + textLength;
	return(result);
}

// Builds the UserList payload: user count in network byte order, then length and name per user
static size_t ChatBuildUserListPayload(const ChatState *state, uint8_t *outPayload) {
	uint16_t networkCount = fplNetworkHostToNetU16((uint16_t)state->userCount);
	fplMemoryCopy(&networkCount, sizeof(networkCount), outPayload);
	size_t size = sizeof(networkCount);
	for (int32_t userIndex = 0; userIndex < state->userCount; ++userIndex) {
		const char *name = state->users[userIndex];
		size_t nameLength = fplGetStringLength(name);
		outPayload[size++] = (uint8_t)nameLength;
		fplMemoryCopy(name, nameLength, outPayload + size);
		size += nameLength;
	}
	return(size);
}

//
// Host
//

// Sends one frame to every client that has joined
static void ChatHostBroadcast(ChatState *state, const ChatFrameType type, const void *payload, const size_t payloadSize) {
	for (uint32_t peerIndex = 0; peerIndex < CHAT_MAX_PEERS; ++peerIndex) {
		ChatPeer *peer = &state->peers[peerIndex];
		if (!peer->isUsed || !peer->hasJoined) {
			continue;
		}
		bool queued = ChatQueueFrame(peer, type, payload, payloadSize);
		if (!queued) {
			// A client that does not read is left behind, the next update disconnects it
			peer->hasJoined = false;
			fplNetworkSocketShutdown(&peer->networkSocket, fplNetworkShutdownMode_Both);
		}
	}
}

static void ChatHostBroadcastUsers(ChatState *state) {
	static uint8_t payload[CHAT_MAX_PAYLOAD_SIZE + CHAT_MAX_USERS * CHAT_NAME_CAPACITY];
	ChatHostRebuildUsers(state);
	size_t payloadSize = ChatBuildUserListPayload(state, payload);
	if (payloadSize <= CHAT_MAX_PAYLOAD_SIZE) {
		ChatHostBroadcast(state, ChatFrameType_UserList, payload, payloadSize);
	}
}

static void ChatHostBroadcastText(ChatState *state, const char *name, const char *text) {
	uint8_t payload[CHAT_MAX_PAYLOAD_SIZE];
	size_t payloadSize = ChatBuildTextPayload(name, text, payload);
	ChatHostBroadcast(state, ChatFrameType_Text, payload, payloadSize);
}

// Whether a name is taken by the host or a client that has joined
static bool ChatHostIsNameTaken(const ChatState *state, const char *name) {
	if (fplIsStringEqual(state->name, name)) {
		return(true);
	}
	for (uint32_t peerIndex = 0; peerIndex < CHAT_MAX_PEERS; ++peerIndex) {
		const ChatPeer *peer = &state->peers[peerIndex];
		if (peer->isUsed && peer->hasJoined && fplIsStringEqual(peer->name, name)) {
			return(true);
		}
	}
	return(false);
}

// Gives a client a name nobody has: the one it asked for, else with a number appended
static void ChatHostChooseName(const ChatState *state, const char *wanted, char *outName) {
	const char *defaultName = "guest";
	const char *baseName = (wanted[0] != 0) ? wanted : defaultName;
	fplCopyString(baseName, outName, CHAT_NAME_CAPACITY);
	const int32_t firstSuffix = 2;
	const size_t suffixReserve = 6;
	// Room for the suffix, so the number never cuts the name off
	char shortenedName[CHAT_NAME_CAPACITY];
	size_t baseLength = fplGetStringLength(baseName);
	size_t shortenedLength = fplMin(baseLength, CHAT_NAME_CAPACITY - suffixReserve);
	fplCopyStringLen(baseName, shortenedLength, shortenedName, sizeof(shortenedName));
	for (int32_t suffix = firstSuffix; ChatHostIsNameTaken(state, outName); ++suffix) {
		fplStringFormat(outName, CHAT_NAME_CAPACITY, "%s-%d", shortenedName, (int)suffix);
	}
}

static void ChatHostHandleFrame(ChatState *state, ChatPeer *peer, const ChatFrameType type, const uint8_t *payload, const size_t payloadSize, bool *outProtocolError) {
	if (type == ChatFrameType_Join && !peer->hasJoined) {
		char wanted[CHAT_NAME_CAPACITY];
		ChatCopyText(payload, payloadSize, wanted, sizeof(wanted));
		ChatHostChooseName(state, wanted, peer->name);
		peer->hasJoined = true;
		ChatLog(state, ChatLogKind_Notice, "%s joined from %s", peer->name, peer->endpointText);
		size_t nameLength = fplGetStringLength(peer->name);
		ChatHostBroadcast(state, ChatFrameType_Join, peer->name, nameLength);
		ChatHostBroadcastUsers(state);
		return;
	}
	if (type == ChatFrameType_Text && peer->hasJoined) {
		char text[CHAT_TEXT_CAPACITY];
		ChatCopyText(payload, payloadSize, text, sizeof(text));
		ChatLog(state, ChatLogKind_Message, "%s: %s", peer->name, text);
		ChatHostBroadcastText(state, peer->name, text);
		return;
	}
	*outProtocolError = true;
}

//
// Client
//

static void ChatClientHandleFrame(ChatState *state, const ChatFrameType type, const uint8_t *payload, const size_t payloadSize, bool *outProtocolError) {
	switch (type) {
		case ChatFrameType_Join:
		case ChatFrameType_Leave:
		{
			char name[CHAT_NAME_CAPACITY];
			ChatCopyText(payload, payloadSize, name, sizeof(name));
			const char *what = (type == ChatFrameType_Join) ? "joined" : "left";
			ChatLog(state, ChatLogKind_Notice, "%s %s", name, what);
		} break;

		case ChatFrameType_Text:
		{
			size_t nameLength = (payloadSize > 0) ? payload[0] : 0;
			if (payloadSize < 1 + nameLength) {
				*outProtocolError = true;
				return;
			}
			char name[CHAT_NAME_CAPACITY];
			char text[CHAT_TEXT_CAPACITY];
			ChatCopyText(payload + 1, nameLength, name, sizeof(name));
			size_t textSize = payloadSize - 1 - nameLength;
			ChatCopyText(payload + 1 + nameLength, textSize, text, sizeof(text));
			ChatLogKind kind = fplIsStringEqual(name, state->name) ? ChatLogKind_OwnMessage : ChatLogKind_Message;
			ChatLog(state, kind, "%s: %s", name, text);
		} break;

		case ChatFrameType_UserList:
		{
			uint16_t networkCount = 0;
			if (payloadSize < sizeof(networkCount)) {
				*outProtocolError = true;
				return;
			}
			fplMemoryCopy(payload, sizeof(networkCount), &networkCount);
			uint16_t count = fplNetworkNetToHostU16(networkCount);
			size_t offset = sizeof(networkCount);
			ChatClearUsers(state);
			for (uint16_t userIndex = 0; userIndex < count; ++userIndex) {
				size_t nameLength = (offset < payloadSize) ? payload[offset] : 0;
				if (offset + 1 + nameLength > payloadSize) {
					*outProtocolError = true;
					return;
				}
				char name[CHAT_NAME_CAPACITY];
				ChatCopyText(payload + offset + 1, nameLength, name, sizeof(name));
				ChatAddUser(state, name);
				offset += 1 + nameLength;
			}
		} break;

		default:
			*outProtocolError = true;
			break;
	}
}

//
// Receiving, the same for both roles
//

// Takes every complete frame out of the receive buffer, a frame may arrive in many pieces or many frames in one
static bool ChatParseFrames(ChatState *state, ChatPeer *peer) {
	size_t offset = 0;
	bool protocolError = false;
	while (!protocolError && peer->receiveSize - offset >= CHAT_LENGTH_FIELD_SIZE) {
		uint16_t networkLength = 0;
		fplMemoryCopy(peer->receiveBuffer + offset, sizeof(networkLength), &networkLength);
		uint16_t length = fplNetworkNetToHostU16(networkLength);
		if (length < CHAT_TYPE_FIELD_SIZE || length > CHAT_TYPE_FIELD_SIZE + CHAT_MAX_PAYLOAD_SIZE) {
			protocolError = true;
			break;
		}
		size_t frameSize = CHAT_LENGTH_FIELD_SIZE + (size_t)length;
		if (peer->receiveSize - offset < frameSize) {
			// The rest of the frame has not arrived yet
			break;
		}
		const uint8_t *frame = peer->receiveBuffer + offset;
		ChatFrameType type = (ChatFrameType)frame[CHAT_LENGTH_FIELD_SIZE];
		const uint8_t *payload = frame + CHAT_LENGTH_FIELD_SIZE + CHAT_TYPE_FIELD_SIZE;
		size_t payloadSize = (size_t)length - CHAT_TYPE_FIELD_SIZE;
		if (state->role == ChatRole_Host) {
			ChatHostHandleFrame(state, peer, type, payload, payloadSize, &protocolError);
		} else {
			ChatClientHandleFrame(state, type, payload, payloadSize, &protocolError);
		}
		offset += frameSize;
	}
	size_t restSize = peer->receiveSize - offset;
	for (size_t byteIndex = 0; byteIndex < restSize; ++byteIndex) {
		peer->receiveBuffer[byteIndex] = peer->receiveBuffer[offset + byteIndex];
	}
	peer->receiveSize = restSize;
	return(!protocolError);
}

// Receives until the socket has nothing more, false with the reason when the connection is over
static bool ChatReceivePeer(ChatState *state, ChatPeer *peer, const char **outReason) {
	for (;;) {
		size_t freeSize = sizeof(peer->receiveBuffer) - peer->receiveSize;
		size_t receivedSize = 0;
		fplNetworkResult receiveResult = fplNetworkSocketReceive(&peer->networkSocket, peer->receiveBuffer + peer->receiveSize, freeSize, fplNetworkReceiveFlags_None, &receivedSize);
		if (receiveResult == fplNetworkResult_WouldBlock) {
			return(true);
		}
		if (receiveResult != fplNetworkResult_Success) {
			*outReason = fplNetworkGetResultName(receiveResult);
			return(false);
		}
		peer->receiveSize += receivedSize;
		bool isValid = ChatParseFrames(state, peer);
		if (!isValid) {
			*outReason = "protocol error";
			return(false);
		}
	}
}

static void ChatClosePeer(ChatPeer *peer) {
	fplNetworkSocketClose(&peer->networkSocket);
	fplClearStruct(peer);
}

//
// Starting and stopping
//

// Turns the address field and the port into an endpoint, a host name is resolved and that blocks the frame for a moment
static bool ChatGetEndpoint(ChatState *state, fplNetworkEndpoint *outEndpoint) {
	const size_t wholeTextLength = 0;
	fplNetworkAddressIPv4 addressIPv4;
	fplNetworkAddressIPv6 addressIPv6;
	uint16_t port = (uint16_t)state->port;
	bool isIPv4 = fplNetworkParseAddressIPv4(state->addressText, wholeTextLength, &addressIPv4);
	if (isIPv4) {
		*outEndpoint = fplNetworkMakeEndpointIPv4(addressIPv4, port);
		return(true);
	}
	bool isIPv6 = fplNetworkParseAddressIPv6(state->addressText, wholeTextLength, &addressIPv6);
	if (isIPv6) {
		const uint32_t noScopeId = 0;
		*outEndpoint = fplNetworkMakeEndpointIPv6(addressIPv6, port, noScopeId);
		return(true);
	}
	const size_t maxEndpointCount = 1;
	size_t foundCount = 0;
	fplNetworkResult resolveResult = fplNetworkResolve(state->addressText, port, fpl_null, outEndpoint, maxEndpointCount, &foundCount);
	state->lastResult = resolveResult;
	if (resolveResult != fplNetworkResult_Success) {
		const char *resultName = fplNetworkGetResultName(resolveResult);
		ChatLog(state, ChatLogKind_Error, "Cannot resolve '%s': %s", state->addressText, resultName);
		return(false);
	}
	return(true);
}

static void ChatStop(ChatState *state) {
	for (uint32_t peerIndex = 0; peerIndex < CHAT_MAX_PEERS; ++peerIndex) {
		ChatPeer *peer = &state->peers[peerIndex];
		if (peer->isUsed) {
			// Whatever is still queued goes out before the close, as far as the socket takes it
			ChatFlushPeer(peer);
			ChatClosePeer(peer);
		}
	}
	fplNetworkSocketClose(&state->listenSocket);
	ChatClearUsers(state);
	if (state->connectionState != ChatConnectionState_Idle) {
		ChatLog(state, ChatLogKind_Notice, "Stopped");
	}
	state->connectionState = ChatConnectionState_Idle;
	ChatSetStatus(state, "Stopped");
}

static void ChatStartHost(ChatState *state, const fplNetworkEndpoint *endpoint) {
	char endpointText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
	fplNetworkFormatEndpoint(endpoint, endpointText, sizeof(endpointText));
	fplNetworkResult result = fplNetworkSocketCreate(endpoint->family, fplNetworkSocketType_Stream, fplNetworkSocketFlags_NonBlocking | fplNetworkSocketFlags_ReuseAddress, &state->listenSocket);
	if (result == fplNetworkResult_Success) {
		result = fplNetworkSocketBind(&state->listenSocket, endpoint);
	}
	if (result == fplNetworkResult_Success) {
		result = fplNetworkSocketListen(&state->listenSocket, chatDefaultBacklog);
	}
	state->lastResult = result;
	if (result != fplNetworkResult_Success) {
		const char *resultName = fplNetworkGetResultName(result);
		ChatLog(state, ChatLogKind_Error, "Cannot host on %s: %s", endpointText, resultName);
		fplNetworkSocketClose(&state->listenSocket);
		ChatSetStatus(state, "Hosting failed: %s", resultName);
		return;
	}
	state->connectionState = ChatConnectionState_Listening;
	ChatHostRebuildUsers(state);
	ChatLog(state, ChatLogKind_Notice, "Hosting on %s as %s", endpointText, state->name);
	ChatSetStatus(state, "Hosting on %s", endpointText);
}

static void ChatStartClient(ChatState *state, const fplNetworkEndpoint *endpoint) {
	ChatPeer *host = &state->peers[0];
	fplClearStruct(host);
	fplNetworkFormatEndpoint(endpoint, host->endpointText, sizeof(host->endpointText));
	fplNetworkResult result = fplNetworkSocketCreate(endpoint->family, fplNetworkSocketType_Stream, fplNetworkSocketFlags_NonBlocking, &host->networkSocket);
	if (result == fplNetworkResult_Success) {
		// A non-blocking connect returns at once, the poll tells when it has finished
		result = fplNetworkSocketConnect(&host->networkSocket, endpoint);
	}
	state->lastResult = result;
	if (result != fplNetworkResult_Success && result != fplNetworkResult_InProgress) {
		const char *resultName = fplNetworkGetResultName(result);
		ChatLog(state, ChatLogKind_Error, "Cannot connect to %s: %s", host->endpointText, resultName);
		ChatClosePeer(host);
		ChatSetStatus(state, "Connecting failed: %s", resultName);
		return;
	}
	host->isUsed = true;
	state->connectionState = ChatConnectionState_Connecting;
	ChatSetStatus(state, "Connecting to %s", host->endpointText);
}

static void ChatStart(ChatState *state) {
	fplNetworkEndpoint endpoint = fplZeroInit;
	bool hasEndpoint = ChatGetEndpoint(state, &endpoint);
	if (!hasEndpoint) {
		ChatSetStatus(state, "'%s' is no address", state->addressText);
		return;
	}
	if (state->name[0] == 0) {
		fplCopyString("anonymous", state->name, sizeof(state->name));
	}
	state->logScrollLines = 0.0f;
	if (state->role == ChatRole_Host) {
		ChatStartHost(state, &endpoint);
	} else {
		ChatStartClient(state, &endpoint);
	}
}

//
// Network update, once per frame
//

static void ChatHostAccept(ChatState *state) {
	fplNetworkSocket acceptedSocket = fplZeroInit;
	fplNetworkEndpoint remoteEndpoint = fplZeroInit;
	fplNetworkResult acceptResult = fplNetworkSocketAccept(&state->listenSocket, fplNetworkSocketFlags_NonBlocking, &acceptedSocket, &remoteEndpoint);
	if (acceptResult != fplNetworkResult_Success) {
		if (acceptResult != fplNetworkResult_WouldBlock) {
			state->lastResult = acceptResult;
		}
		return;
	}
	for (uint32_t peerIndex = 0; peerIndex < CHAT_MAX_PEERS; ++peerIndex) {
		ChatPeer *peer = &state->peers[peerIndex];
		if (!peer->isUsed) {
			fplClearStruct(peer);
			peer->networkSocket = acceptedSocket;
			peer->isUsed = true;
			fplNetworkFormatEndpoint(&remoteEndpoint, peer->endpointText, sizeof(peer->endpointText));
			return;
		}
	}
	ChatLog(state, ChatLogKind_Error, "Rejected a connection, the chat is full");
	fplNetworkSocketClose(&acceptedSocket);
}

// A client is gone: the others learn who left
static void ChatHostDropPeer(ChatState *state, ChatPeer *peer, const char *reason) {
	bool hadJoined = peer->hasJoined;
	char name[CHAT_NAME_CAPACITY];
	fplCopyString(peer->name, name, sizeof(name));
	// What is still queued goes out first, as far as the socket takes it, so a client learns why it was dropped
	ChatFlushPeer(peer);
	ChatClosePeer(peer);
	if (hadJoined) {
		ChatLog(state, ChatLogKind_Notice, "%s left (%s)", name, reason);
		size_t nameLength = fplGetStringLength(name);
		ChatHostBroadcast(state, ChatFrameType_Leave, name, nameLength);
		ChatHostBroadcastUsers(state);
	}
}

static void ChatUpdateNetwork(ChatState *state) {
	if (state->connectionState == ChatConnectionState_Idle) {
		return;
	}
	const size_t firstPeerEntry = 1;
	fplNetworkPollEntry *listenEntry = &state->pollEntries[0];
	fplClearStruct(listenEntry);
	if (state->connectionState == ChatConnectionState_Listening) {
		listenEntry->networkSocket = &state->listenSocket;
		listenEntry->requestedFlags = fplNetworkPollFlags_Read;
	}
	for (uint32_t peerIndex = 0; peerIndex < CHAT_MAX_PEERS; ++peerIndex) {
		ChatPeer *peer = &state->peers[peerIndex];
		fplNetworkPollEntry *entry = &state->pollEntries[firstPeerEntry + peerIndex];
		fplClearStruct(entry);
		if (!peer->isUsed) {
			continue;
		}
		entry->networkSocket = &peer->networkSocket;
		bool isConnecting = (state->connectionState == ChatConnectionState_Connecting);
		// A connect has finished when the socket is writable
		entry->requestedFlags = isConnecting ? fplNetworkPollFlags_Write : fplNetworkPollFlags_Read;
		if (peer->sendSize > 0) {
			entry->requestedFlags |= fplNetworkPollFlags_Write;
		}
	}
	size_t entryCount = firstPeerEntry + CHAT_MAX_PEERS;
	size_t readyCount = 0;
	fplNetworkResult pollResult = fplNetworkPoll(state->pollEntries, entryCount, chatPollTimeout, &readyCount);
	if (pollResult == fplNetworkResult_Timeout) {
		return;
	}
	if (pollResult != fplNetworkResult_Success) {
		state->lastResult = pollResult;
		return;
	}

	for (uint32_t peerIndex = 0; peerIndex < CHAT_MAX_PEERS; ++peerIndex) {
		ChatPeer *peer = &state->peers[peerIndex];
		const fplNetworkPollEntry *entry = &state->pollEntries[firstPeerEntry + peerIndex];
		if (!peer->isUsed || entry->returnedFlags == fplNetworkPollFlags_None) {
			continue;
		}
		const char *closeReason = "";
		bool isOpen = true;
		if (state->connectionState == ChatConnectionState_Connecting) {
			// The outcome of the connect is the error of the socket
			fplNetworkResult connectResult = fplNetworkSocketGetError(&peer->networkSocket);
			state->lastResult = connectResult;
			if (connectResult != fplNetworkResult_Success) {
				const char *resultName = fplNetworkGetResultName(connectResult);
				ChatLog(state, ChatLogKind_Error, "Cannot connect to %s: %s", peer->endpointText, resultName);
				ChatClosePeer(peer);
				state->connectionState = ChatConnectionState_Idle;
				ChatSetStatus(state, "Connecting failed: %s", resultName);
				return;
			}
			state->connectionState = ChatConnectionState_Connected;
			size_t nameLength = fplGetStringLength(state->name);
			ChatQueueFrame(peer, ChatFrameType_Join, state->name, nameLength);
			ChatLog(state, ChatLogKind_Notice, "Connected to %s as %s", peer->endpointText, state->name);
			ChatSetStatus(state, "Connected to %s", peer->endpointText);
		} else if ((entry->returnedFlags & (fplNetworkPollFlags_Read | fplNetworkPollFlags_HangUp | fplNetworkPollFlags_Error)) != fplNetworkPollFlags_None) {
			isOpen = ChatReceivePeer(state, peer, &closeReason);
		}
		if (isOpen && peer->sendSize > 0) {
			fplNetworkResult flushResult = ChatFlushPeer(peer);
			if (flushResult != fplNetworkResult_Success) {
				closeReason = fplNetworkGetResultName(flushResult);
				isOpen = false;
			}
		}
		if (isOpen) {
			continue;
		}
		if (state->role == ChatRole_Host) {
			ChatHostDropPeer(state, peer, closeReason);
		} else {
			ChatLog(state, ChatLogKind_Error, "The connection to the host has ended: %s", closeReason);
			ChatClosePeer(peer);
			ChatClearUsers(state);
			state->connectionState = ChatConnectionState_Idle;
			ChatSetStatus(state, "Disconnected: %s", closeReason);
		}
	}

	if ((listenEntry->returnedFlags & fplNetworkPollFlags_Read) == fplNetworkPollFlags_Read) {
		ChatHostAccept(state);
	}
}

// Sends what was typed: the host shows and passes it on itself, a client sends it to the host which passes it back
static void ChatSendText(ChatState *state, const char *text) {
	if (text[0] == 0) {
		return;
	}
	if (state->connectionState == ChatConnectionState_Listening) {
		ChatLog(state, ChatLogKind_OwnMessage, "%s: %s", state->name, text);
		ChatHostBroadcastText(state, state->name, text);
	} else if (state->connectionState == ChatConnectionState_Connected) {
		size_t textLength = fplGetStringLength(text);
		bool queued = ChatQueueFrame(&state->peers[0], ChatFrameType_Text, text, textLength);
		if (!queued) {
			ChatLog(state, ChatLogKind_Error, "The host does not read fast enough, the message was dropped");
		}
	} else {
		ChatLog(state, ChatLogKind_Error, "Not connected, press Start first");
	}
}

//
// User interface
//

static fuiColor ChatGetLogColor(const fuiTheme *theme, const ChatLogKind kind, const bool isDark) {
	switch (kind) {
		case ChatLogKind_Notice:
			return(theme->textMutedColor);
		case ChatLogKind_OwnMessage:
			return(theme->accentColor);
		case ChatLogKind_Error:
		{
			const fuiColor darkErrorColor = fuiColorRGBA(1.0f, 0.45f, 0.40f, 1.0f);
			const fuiColor lightErrorColor = fuiColorRGBA(0.75f, 0.10f, 0.08f, 1.0f);
			return(isDark ? darkErrorColor : lightErrorColor);
		}
		default:
			return(theme->textColor);
	}
}

static void ChatBuildConnectionBar(fuiContext *ui, ChatState *state, const float rowHeight) {
	bool isIdle = (state->connectionState == ChatConnectionState_Idle);
	fuiBeginStack(ui, "connection", fuiAxis_Horizontal, fuiDock_Top, rowHeight, FUI_SPACING_FROM_THEME);
	fuiRect hostRect = fuiLayoutSlot(ui, chatRoleWidth);
	fuiRect clientRect = fuiLayoutSlot(ui, chatRoleWidth);
	int32_t role = state->role;
	fuiRadio(ui, hostRect, "Host", &role, ChatRole_Host);
	fuiRadio(ui, clientRect, "Client", &role, ChatRole_Client);
	// The role, the address and the name only change while the chat is stopped
	if (isIdle) {
		state->role = role;
	}
	fuiRect addressCaptionRect = fuiLayoutSlot(ui, chatCaptionWidth);
	fuiLabel(ui, addressCaptionRect, "Address");
	fuiRect addressRect = fuiLayoutSlot(ui, chatAddressWidth);
	fuiTextInput(ui, addressRect, "address", state->addressText, (int32_t)sizeof(state->addressText));
	fuiRect portCaptionRect = fuiLayoutSlot(ui, chatCaptionWidth * 0.6f);
	fuiLabel(ui, portCaptionRect, "Port");
	fuiRect portRect = fuiLayoutSlot(ui, chatPortWidth);
	fuiInputInt(ui, portRect, "port", &state->port, chatPortMin, chatPortMax, chatPortStep);
	fuiRect nameCaptionRect = fuiLayoutSlot(ui, chatCaptionWidth * 0.7f);
	fuiLabel(ui, nameCaptionRect, "Name");
	fuiRect nameRect = fuiLayoutSlot(ui, chatNameWidth);
	fuiTextInput(ui, nameRect, "name", state->name, (int32_t)sizeof(state->name));
	fuiRect buttonRect = fuiLayoutSlot(ui, chatButtonWidth);
	const char *buttonLabel = isIdle ? "Start" : "Stop";
	bool isButtonClicked = fuiButton(ui, buttonRect, buttonLabel);
	fuiEndStack(ui);
	if (isButtonClicked || state->startRequested) {
		state->startRequested = false;
		if (isIdle) {
			ChatStart(state);
		} else {
			ChatStop(state);
		}
	}
}

static void ChatBuildInputRow(fuiContext *ui, ChatState *state, const float rowHeight) {
	fuiBeginStack(ui, "input", fuiAxis_Horizontal, fuiDock_Bottom, rowHeight, FUI_SPACING_FROM_THEME);
	fuiRect remaining = fuiLayoutRemaining(ui);
	float inputWidth = remaining.w - chatButtonWidth - chatRowPadding;
	fuiRect inputRect = fuiLayoutSlot(ui, inputWidth);
	// Enter sends and the field keeps the keyboard, so the next line can be typed right away
	fuiId inputId = fuiGetId(ui, "message");
	fuiId focusedId = fuiGetFocusedId(ui);
	bool wasFocused = (focusedId == inputId);
	fuiTextInput(ui, inputRect, "message", state->inputText, (int32_t)sizeof(state->inputText));
	bool isEnterPressed = wasFocused && fuiKeyWentDown(ui, fuiKey_Return);
	fuiRect sendRect = fuiLayoutSlot(ui, chatButtonWidth);
	bool isSendClicked = fuiButton(ui, sendRect, "Send");
	fuiEndStack(ui);
	if (isEnterPressed || isSendClicked) {
		ChatSendText(state, state->inputText);
		state->inputText[0] = 0;
		fuiSetFocusedId(ui, inputId);
	}
}

// Draws the newest lines at the bottom, the wheel scrolls back into the history
static void ChatBuildMessageView(fuiContext *ui, ChatState *state) {
	const fuiTheme *theme = fuiGetTheme(ui);
	fuiRect viewRect = fuiLayoutRemaining(ui);
	float lineHeight = fuiGetLineHeight(ui, theme->fontHeight);
	uint32_t storedLineCount = fplMin(state->logCount, (uint32_t)CHAT_LOG_LINE_COUNT);
	fuiId viewId = fuiGetId(ui, "messageview");
	fuiInteraction interaction = fuiInteract(ui, viewId, viewRect);
	if (interaction.isHovered) {
		float wheelDelta = fuiGetMouseWheelDelta(ui);
		state->logScrollLines += wheelDelta * chatWheelLines;
	}
	float maxScrollLines = (float)storedLineCount;
	state->logScrollLines = fplMax(0.0f, fplMin(state->logScrollLines, maxScrollLines));
	uint32_t skippedLineCount = (uint32_t)state->logScrollLines;
	fuiPushClip(ui, viewRect);
	float lineBottom = viewRect.y + viewRect.h;
	for (uint32_t lineOffset = skippedLineCount; lineOffset < storedLineCount; ++lineOffset) {
		float lineTop = lineBottom - lineHeight;
		if (lineTop + lineHeight < viewRect.y) {
			break;
		}
		uint32_t lineIndex = (state->logCount - 1 - lineOffset) % CHAT_LOG_LINE_COUNT;
		const ChatLogLine *line = &state->logLines[lineIndex];
		fuiColor color = ChatGetLogColor(theme, line->kind, state->theme.isDark);
		size_t textLength = fplGetStringLength(line->text);
		fuiVec2 position = fuiV2(viewRect.x, lineTop);
		fuiDrawText(ui, line->text, textLength, position, theme->fontHeight, color);
		lineBottom = lineTop;
	}
	fuiPopClip(ui);
}

static void ChatBuildStatusBar(fuiContext *ui, ChatState *state, const fuiRect statusRect) {
	char usersText[CHAT_STATUS_CAPACITY];
	char resultText[CHAT_STATUS_CAPACITY];
	const char *resultName = fplNetworkGetResultName(state->lastResult);
	fplStringFormat(usersText, sizeof(usersText), "%d users", (int)state->userCount);
	fplStringFormat(resultText, sizeof(resultText), "Last result: %s", resultName);
	fuiBeginStatusBar(ui, "status", statusRect);
	fuiStatusText(ui, state->statusText);
	fuiStatusTextRight(ui, resultText);
	fuiStatusTextRight(ui, usersText);
	fuiEndStatusBar(ui);
}

static void ChatBuildInterface(fuiContext *ui, ChatState *state) {
	const fuiTheme *theme = fuiGetTheme(ui);
	float lineHeight = fuiGetLineHeight(ui, theme->fontHeight);
	float rowHeight = lineHeight + chatRowPadding;
	float statusBarHeight = fuiStatusBarHeight(ui);
	fuiRect statusRect = fuiLayoutDock(ui, fuiDock_Bottom, statusBarHeight);
	ChatBuildConnectionBar(ui, state, rowHeight);
	ChatBuildInputRow(ui, state, rowHeight);
	fuiBeginPanel(ui, "Users", fuiDock_Right, 0.0f, 0.0f, chatUserPanelWidth, 0.0f);
	fuiRect listRect = fuiLayoutRemaining(ui);
	fuiListBox(ui, listRect, "userlist", state->userPointers, state->userCount, &state->selectedUser);
	fuiEndPanel(ui);
	fuiBeginPanel(ui, "Messages", fuiDock_Fill, 0.0f, 0.0f, 0.0f, 0.0f);
	ChatBuildMessageView(ui, state);
	fuiEndPanel(ui);
	ChatBuildStatusBar(ui, state, statusRect);
}

//
// Arguments
//

static void ChatPrintUsage(void) {
	fplConsoleOut("Usage: FPL_Chat [options]\n");
	fplConsoleOut("  --host                Host the chat (default)\n");
	fplConsoleOut("  --client              Join a chat\n");
	fplConsoleOut("  --address <address>   Address to host on or to connect to, default " CHAT_DEFAULT_ADDRESS "\n");
	fplConsoleOut("  --port <port>         Port, default 7778\n");
	fplConsoleOut("  --name <name>         Name in the chat\n");
	fplConsoleOut("  --start               Start right away instead of waiting for the Start button\n");
	fplConsoleOut("  --send <text>         Send the text once the chat has started\n");
	fplConsoleOut("  --quit-after <s>      Close the window after that many seconds\n");
	fplConsoleOut("  --theme=<mode>        auto (default, like the desktop), light or dark\n");
	fplConsoleOut("  --help                Print this help\n");
}

static bool ChatParseArguments(ChatState *state, const int argc, char **argv, bool *outShowHelp) {
	*outShowHelp = false;
	for (int argIndex = 1; argIndex < argc; ++argIndex) {
		const char *arg = argv[argIndex];
		bool hasValue = (argIndex + 1) < argc;
		const char *value = hasValue ? argv[argIndex + 1] : fpl_null;
		if (fuiFplThemeParseArgument(arg, &state->theme.mode)) {
			continue;
		} else if (fplIsStringEqual(arg, "--help")) {
			*outShowHelp = true;
		} else if (fplIsStringEqual(arg, "--host")) {
			state->role = ChatRole_Host;
		} else if (fplIsStringEqual(arg, "--client")) {
			state->role = ChatRole_Client;
		} else if (fplIsStringEqual(arg, "--start")) {
			state->startRequested = true;
		} else if (fplIsStringEqual(arg, "--address") && hasValue) {
			fplCopyString(value, state->addressText, sizeof(state->addressText));
			++argIndex;
		} else if (fplIsStringEqual(arg, "--port") && hasValue) {
			int32_t port = fplStringToS32(value);
			if (port < chatPortMin || port > chatPortMax) {
				fplConsoleFormatError("Invalid port '%s'\n", value);
				return(false);
			}
			state->port = port;
			++argIndex;
		} else if (fplIsStringEqual(arg, "--name") && hasValue) {
			fplCopyString(value, state->name, sizeof(state->name));
			++argIndex;
		} else if (fplIsStringEqual(arg, "--send") && hasValue) {
			state->pendingSendText = value;
			++argIndex;
		} else if (fplIsStringEqual(arg, "--quit-after") && hasValue) {
			int32_t seconds = fplStringToS32(value);
			if (seconds <= 0) {
				fplConsoleFormatError("Invalid number of seconds '%s'\n", value);
				return(false);
			}
			state->quitAfterSeconds = (double)seconds;
			++argIndex;
		} else {
			fplConsoleFormatError("Unknown argument or missing value: '%s'\n", arg);
			return(false);
		}
	}
	return(true);
}

// The automation of the arguments: send once the chat is up, quit when the time is over
static void ChatUpdateAutomation(ChatState *state) {
	bool isUp = (state->connectionState == ChatConnectionState_Listening) || (state->connectionState == ChatConnectionState_Connected && state->userCount > 0);
	if (state->pendingSendText != fpl_null && isUp) {
		ChatSendText(state, state->pendingSendText);
		state->pendingSendText = fpl_null;
	}
	if (state->quitAfterSeconds > 0.0) {
		fplTimestamp now = fplTimestampQuery();
		double elapsedSeconds = fplTimestampElapsed(state->startTime, now);
		if (elapsedSeconds >= state->quitAfterSeconds) {
			state->isRunning = false;
		}
	}
}

int main(int argc, char **argv) {
	static ChatState state;
	state.role = ChatRole_Host;
	state.port = CHAT_DEFAULT_PORT;
	state.selectedUser = -1;
	state.isRunning = true;
	fuiFplThemeInit(&state.theme, fuiThemeMode_Auto);
	state.lastResult = fplNetworkResult_Success;
	fplCopyString(CHAT_DEFAULT_ADDRESS, state.addressText, sizeof(state.addressText));
	fplCopyString("user", state.name, sizeof(state.name));
	fplCopyString("Stopped, choose host or client and press Start", state.statusText, sizeof(state.statusText));
	bool showHelp = false;
	bool parsed = ChatParseArguments(&state, argc, argv, &showHelp);
	if (!parsed || showHelp) {
		ChatPrintUsage();
		int exitCode = parsed ? 0 : chatExitCodeArguments;
		return(exitCode);
	}

	fplSettings settings = fplZeroInit;
	fplSetDefaultSettings(&settings);
	fplStringFormat(settings.window.title, fplArrayCount(settings.window.title), "FPL Chat - %s", state.name);
	settings.window.windowSize.width = CHAT_WINDOW_WIDTH;
	settings.window.windowSize.height = CHAT_WINDOW_HEIGHT;
	settings.video.backend = fplVideoBackendType_OpenGL;
	settings.video.graphics.opengl.compatibilityFlags = fplOpenGLCompatibilityFlags_Core;
	settings.video.graphics.opengl.majorVersion = CHAT_GL_MAJOR_VERSION;
	settings.video.graphics.opengl.minorVersion = CHAT_GL_MINOR_VERSION;
	settings.video.isVSync = true;
	if (!fplPlatformInit(fplInitFlags_Window | fplInitFlags_Video | fplInitFlags_Network, &settings)) {
		const char *lastError = fplGetLastError();
		fplConsoleFormatError("Platform initialization failed: %s\n", lastError);
		return(chatExitCodeFailure);
	}
	if (!fglLoadOpenGL(true)) {
		fplConsoleError("Failed to load OpenGL\n");
		fplPlatformRelease();
		return(chatExitCodeFailure);
	}
	fuiGL3Backend backend;
	if (!fuiGL3Init(&backend)) {
		fplConsoleFormatError("Failed to initialize the OpenGL 3.3 backend: %s\n", backend.errorLog);
		fglUnloadOpenGL();
		fplPlatformRelease();
		return(chatExitCodeFailure);
	}

	// The font is one of the embedded ones, baked once into an atlas
	fuiStbttFont bakedFont;
	fuiStbttBakeSettings bakeSettings = fuiStbttDefaultBakeSettings();
	bakeSettings.pixelHeight = CHAT_FONT_PIXEL_HEIGHT;
	bakeSettings.atlasWidth = CHAT_FONT_ATLAS_SIDE;
	bakeSettings.atlasHeight = CHAT_FONT_ATLAS_SIDE;
	uint32_t atlasTexture = 0;
	bool hasFont = fuiStbttFontBake(&bakedFont, ptr_fontBitstreamVeraRegular, &bakeSettings);
	if (hasFont) {
		hasFont = fuiGL3UploadFontAtlas(bakedFont.atlasPixels, bakedFont.atlasWidth, bakedFont.atlasHeight, &atlasTexture);
	}
	fuiFont font = fuiZeroFont();
	if (hasFont) {
		font = fuiStbttFontToFuiFont(&bakedFont, (fuiTextureId)atlasTexture);
	}
	fuiContext ui;
	if (!hasFont || !fuiInit(&ui, &font, fpl_null)) {
		fplConsoleError("Failed to set up the font or the user interface\n");
		fuiGL3Release(&backend);
		fglUnloadOpenGL();
		fplPlatformRelease();
		return(chatExitCodeFailure);
	}
	fuiPlatform platform = fplZeroInit;
	platform.getClipboardText = fuiFplGetClipboardText;
	platform.setClipboardText = fuiFplSetClipboardText;
	fuiSetPlatform(&ui, &platform);

	fuiFplInput bridge;
	fuiFplInputInit(&bridge);
	state.startTime = fplTimestampQuery();
	const fuiColor darkClearColor = fuiColorRGBA(0.07f, 0.08f, 0.10f, 1.0f);
	const fuiColor lightClearColor = fuiColorRGBA(0.80f, 0.83f, 0.87f, 1.0f);
	while (state.isRunning && fplWindowUpdate()) {
		fuiFplInputPumpEvents(&bridge);
		fuiFplInputBuild(&bridge);

		// The network first, so the interface of this frame shows what has just arrived
		ChatUpdateNetwork(&state);
		ChatUpdateAutomation(&state);

		(void)fuiFplThemeApply(&state.theme, &ui, bridge.windowHasFocus);
		fuiBeginFrame(&ui, &bridge.input, fuiPass_Both);
		ChatBuildInterface(&ui, &state);
		fuiEndFrame(&ui);

		int32_t windowWidth = (int32_t)bridge.input.windowSize.x;
		int32_t windowHeight = (int32_t)bridge.input.windowSize.y;
		glViewport(0, 0, (GLsizei)windowWidth, (GLsizei)windowHeight);
		const fuiColor clearColor = state.theme.isDark ? darkClearColor : lightClearColor;
		glClearColor(clearColor.r, clearColor.g, clearColor.b, clearColor.a);
		glClear(GL_COLOR_BUFFER_BIT);
		const fuiDrawData *drawData = fuiGetDrawData(&ui);
		fuiGL3Render(&backend, drawData);
		fplVideoFlip();
	}

	ChatStop(&state);
	fuiRelease(&ui);
	fuiGL3DeleteTexture(atlasTexture);
	fuiStbttFontRelease(&bakedFont);
	fuiGL3Release(&backend);
	fglUnloadOpenGL();
	fplPlatformRelease();
	return(0);
}

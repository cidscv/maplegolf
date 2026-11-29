#include "net_link.h"

#include <SDL3/SDL.h>
#include <enet/enet.h>

#define CHANNEL_COUNT 1
// How long the others have to hear that the links close
#define CLOSE_TIMEOUT_MS 1000
#define CLOSE_SLICE_MS 50
// Events made of one of the network's, such as each link that closes when
// the relay goes
#define QUEUE_MAX (NET_LINK_MAX + 2)

typedef enum LinkMode {
    LINK_MODE_NONE,
    LINK_MODE_DIRECT_HOST,
    LINK_MODE_DIRECT_GUEST,
    LINK_MODE_RELAY_HOST,
    LINK_MODE_RELAY_GUEST,
} LinkMode;

static bool f_IsStarted;
static LinkMode f_Mode;
static ENetHost *f_Host;
// Straight between games: each link's peer
static ENetPeer *f_Peers[NET_LINK_MAX];
// Through a relay: the relay, and which links are up
static ENetPeer *f_Relay;
static bool f_IsUp[NET_LINK_MAX];
// Links that this game closed, whose messages it no longer hears
static bool f_IsClosing[NET_LINK_MAX];
static RelayMessage f_Request; // CREATE or JOIN, sent once connected
static ENetPacket *f_Received; // The last RECEIVED's, until the next poll
static NetLinkEvent f_Queue[QUEUE_MAX];
static int f_QueueStart;
static int f_QueueCount;

static bool IsRelay(void) {
    return f_Mode == LINK_MODE_RELAY_HOST || f_Mode == LINK_MODE_RELAY_GUEST;
}

static void Queue(NetLinkEventType type, int link) {
    NetLinkEvent *event;

    if (f_QueueCount == QUEUE_MAX) {
        return;
    }

    event = &f_Queue[(f_QueueStart + f_QueueCount) % QUEUE_MAX];
    SDL_zerop(event);
    event->type = type;
    event->link = link;
    f_QueueCount++;
}

static bool Unqueue(NetLinkEvent *event) {
    if (f_QueueCount == 0) {
        return false;
    }

    *event = f_Queue[f_QueueStart];
    f_QueueStart = (f_QueueStart + 1) % QUEUE_MAX;
    f_QueueCount--;
    return true;
}

static bool IsLink(int link) {
    return link >= 0 && link < NET_LINK_MAX;
}

bool StartNetLinks(void) {
    SDL_assert(!f_IsStarted);
    f_Mode = LINK_MODE_NONE;
    SDL_zeroa(f_Peers);
    SDL_zeroa(f_IsUp);
    SDL_zeroa(f_IsClosing);
    f_Relay = NULL;
    f_Received = NULL;
    f_QueueStart = 0;
    f_QueueCount = 0;
    f_IsStarted = enet_initialize() == 0;
    return f_IsStarted;
}

// --- Straight between games ---

bool ListenForNetLinks(uint16_t port) {
    ENetAddress address = {.host = ENET_HOST_ANY, .port = port};

    f_Host = enet_host_create(&address, NET_LINK_MAX - 1, CHANNEL_COUNT, 0, 0);
    if (f_Host == NULL) {
        return false;
    }

    f_Mode = LINK_MODE_DIRECT_HOST;
    return true;
}

static bool Connect(const char *name, uint16_t port, ENetPeer **peer) {
    ENetAddress address = {.port = port};

    if (enet_address_set_host(&address, name) != 0) {
        return false;
    }

    f_Host = enet_host_create(NULL, 1, CHANNEL_COUNT, 0, 0);
    if (f_Host == NULL) {
        return false;
    }

    *peer = enet_host_connect(f_Host, &address, CHANNEL_COUNT, 0);
    return *peer != NULL;
}

bool ConnectNetLink(const char *name, uint16_t port) {
    f_Mode = LINK_MODE_DIRECT_GUEST;
    return Connect(name, port, &f_Peers[0]);
}

static int FindPeerLink(const ENetPeer *peer) {
    int link;

    for (link = 0; link < NET_LINK_MAX; link++) {
        if (f_Peers[link] == peer) {
            return link;
        }
    }

    return -1;
}

// Makes one of the network's events an event of the links, if it is one
static bool TakeDirectEvent(ENetEvent *network, NetLinkEvent *event) {
    int link = FindPeerLink(network->peer);

    SDL_zerop(event);
    switch (network->type) {
        case ENET_EVENT_TYPE_CONNECT:
            if (f_Mode == LINK_MODE_DIRECT_HOST) {
                // A guest takes the first free link from 1, of which there
                // are as many as the host has peers
                for (link = 1; link < NET_LINK_MAX && f_Peers[link] != NULL; link++) {
                }

                if (link == NET_LINK_MAX) {
                    enet_peer_reset(network->peer);
                    return false;
                }

                f_Peers[link] = network->peer;
                f_IsClosing[link] = false;
            }
            else if (link != 0) {
                return false;
            }

            event->type = NET_LINK_CONNECTED;
            event->link = link;
            return true;
        case ENET_EVENT_TYPE_RECEIVE:
            if (link < 0 || f_IsClosing[link]) {
                enet_packet_destroy(network->packet);
                return false;
            }

            f_Received = network->packet;
            event->type = NET_LINK_RECEIVED;
            event->link = link;
            event->bytes = network->packet->data;
            event->size = network->packet->dataLength;
            return true;
        case ENET_EVENT_TYPE_DISCONNECT:
            if (link < 0) {
                return false;
            }

            f_Peers[link] = NULL;
            if (f_IsClosing[link]) {
                f_IsClosing[link] = false;
                return false;
            }

            event->type = NET_LINK_CLOSED;
            event->link = link;
            return true;
        case ENET_EVENT_TYPE_NONE:
            break;
    }

    return false;
}

// --- Through a relay ---

static void SendToRelay(const RelayMessage *message) {
    static uint8_t bytes[RELAY_MESSAGE_SIZE_MAX];
    const size_t size = EncodeRelayMessage(message, bytes);
    ENetPacket *packet;

    if (size == 0 || f_Relay == NULL) {
        return;
    }

    packet = enet_packet_create(bytes, size, ENET_PACKET_FLAG_RELIABLE);
    if (packet != NULL && enet_peer_send(f_Relay, 0, packet) != 0) {
        enet_packet_destroy(packet);
    }
}

bool OpenRelayRoom(const char *relayName, uint16_t relayPort) {
    f_Mode = LINK_MODE_RELAY_HOST;
    SDL_zero(f_Request);
    f_Request.type = RELAY_MESSAGE_CREATE;
    f_Request.as.create.magic = RELAY_MAGIC;
    f_Request.as.create.version = RELAY_PROTOCOL_VERSION;
    return Connect(relayName, relayPort, &f_Relay);
}

bool JoinRelayRoom(const char *relayName, uint16_t relayPort, const char *code) {
    f_Mode = LINK_MODE_RELAY_GUEST;
    SDL_zero(f_Request);
    f_Request.type = RELAY_MESSAGE_JOIN;
    f_Request.as.join.magic = RELAY_MAGIC;
    f_Request.as.join.version = RELAY_PROTOCOL_VERSION;
    SDL_strlcpy(f_Request.as.join.code, code, sizeof(f_Request.as.join.code));
    return IsRelayCode(code) && Connect(relayName, relayPort, &f_Relay);
}

static bool OpenRelayLink(int link, NetLinkEvent *event) {
    if (!IsLink(link) || f_IsUp[link]) {
        return false;
    }

    f_IsUp[link] = true;
    f_IsClosing[link] = false;
    event->type = NET_LINK_CONNECTED;
    event->link = link;
    return true;
}

static bool CloseRelayLink(int link, NetLinkEvent *event) {
    const bool wasUp = IsLink(link) && f_IsUp[link];

    if (IsLink(link)) {
        f_IsUp[link] = false;
        f_IsClosing[link] = false;
    }

    event->type = NET_LINK_CLOSED;
    event->link = link;
    return wasUp;
}

static bool TakeRelayMessage(ENetPacket *packet, NetLinkEvent *event) {
    RelayMessage message;
    int link;

    if (!DecodeRelayMessage(packet->data, packet->dataLength, &message)) {
        return false;
    }

    switch (message.type) {
        case RELAY_MESSAGE_CREATED:
            if (f_Mode != LINK_MODE_RELAY_HOST) {
                return false;
            }

            event->type = NET_LINK_ROOM_OPENED;
            SDL_strlcpy(event->code, message.as.created.code, sizeof(event->code));
            return true;
        case RELAY_MESSAGE_JOINED:
            return f_Mode == LINK_MODE_RELAY_GUEST && OpenRelayLink(0, event);
        case RELAY_MESSAGE_REFUSED:
            event->type = NET_LINK_REFUSED;
            event->refusal = message.as.refused.reason;
            return true;
        case RELAY_MESSAGE_GUEST_JOINED:
            link = message.as.guest.place;
            return f_Mode == LINK_MODE_RELAY_HOST && link != 0 && OpenRelayLink(link, event);
        case RELAY_MESSAGE_GUEST_LEFT:
            link = message.as.guest.place;
            return f_Mode == LINK_MODE_RELAY_HOST && link != 0 && CloseRelayLink(link, event);
        case RELAY_MESSAGE_DATA:
            link = (f_Mode == LINK_MODE_RELAY_HOST) ? message.as.data.place : 0;
            if (!IsLink(link) || !f_IsUp[link] || f_IsClosing[link]) {
                return false;
            }

            f_Received = packet;
            event->type = NET_LINK_RECEIVED;
            event->link = link;
            event->bytes = message.as.data.bytes;
            event->size = message.as.data.size;
            return true;
        case RELAY_MESSAGE_CREATE:
        case RELAY_MESSAGE_JOIN:
        case RELAY_MESSAGE_KICK:
            break;
    }

    return false;
}

static bool TakeRelayEvent(ENetEvent *network, NetLinkEvent *event) {
    int link;

    SDL_zerop(event);
    if (network->peer != f_Relay) {
        if (network->type == ENET_EVENT_TYPE_RECEIVE) {
            enet_packet_destroy(network->packet);
        }

        return false;
    }

    switch (network->type) {
        case ENET_EVENT_TYPE_CONNECT:
            SendToRelay(&f_Request);
            return false;
        case ENET_EVENT_TYPE_RECEIVE:
            if (TakeRelayMessage(network->packet, event)) {
                return true;
            }

            if (f_Received != network->packet) {
                enet_packet_destroy(network->packet);
            }

            return false;
        case ENET_EVENT_TYPE_DISCONNECT:
            // Without the relay, every link is down; a guest that never got
            // in hears that its link to the host never came up. Unless the
            // host closed the room, the relay itself is gone.
            f_Relay = NULL;
            for (link = 0; link < NET_LINK_MAX; link++) {
                if (f_IsUp[link] || (link == 0 && f_Mode == LINK_MODE_RELAY_GUEST)) {
                    f_IsUp[link] = false;
                    Queue(NET_LINK_CLOSED, link);
                }
            }

            if (f_Mode == LINK_MODE_RELAY_HOST || network->data != RELAY_GOODBYE_ROOM_CLOSED) {
                Queue(NET_LINK_RELAY_LOST, -1);
            }

            return Unqueue(event);
        case ENET_EVENT_TYPE_NONE:
            break;
    }

    return false;
}

// --- Either way ---

bool PollNetLinks(int timeoutMs, NetLinkEvent *event) {
    const Uint64 deadline = SDL_GetTicks() + (Uint64)SDL_max(timeoutMs, 0);

    if (f_Received != NULL) {
        enet_packet_destroy(f_Received);
        f_Received = NULL;
    }

    if (Unqueue(event)) {
        return true;
    }

    if (f_Host == NULL) {
        return false;
    }

    while (true) {
        const Uint64 now = SDL_GetTicks();
        const enet_uint32 wait = (now < deadline) ? (enet_uint32)(deadline - now) : 0;
        ENetEvent network;

        if (enet_host_service(f_Host, &network, wait) <= 0) {
            return false;
        }

        if (IsRelay() ? TakeRelayEvent(&network, event) : TakeDirectEvent(&network, event)) {
            return true;
        }
    }
}

void SendOverNetLink(int link, const uint8_t *bytes, size_t size) {
    ENetPacket *packet;

    if (!IsLink(link) || f_IsClosing[link]) {
        return;
    }

    if (IsRelay()) {
        RelayMessage message = {.type = RELAY_MESSAGE_DATA};

        if (!f_IsUp[link]) {
            return;
        }

        message.as.data.place = (uint8_t)((f_Mode == LINK_MODE_RELAY_HOST) ? link : 0);
        message.as.data.bytes = bytes;
        message.as.data.size = size;
        SendToRelay(&message);
        return;
    }

    if (f_Peers[link] == NULL) {
        return;
    }

    packet = enet_packet_create(bytes, size, ENET_PACKET_FLAG_RELIABLE);
    if (packet != NULL && enet_peer_send(f_Peers[link], 0, packet) != 0) {
        enet_packet_destroy(packet);
    }
}

void CloseNetLink(int link) {
    if (!IsLink(link) || f_IsClosing[link]) {
        return;
    }

    if (f_Mode == LINK_MODE_RELAY_HOST) {
        RelayMessage kick = {.type = RELAY_MESSAGE_KICK};

        if (f_IsUp[link]) {
            kick.as.guest.place = (uint8_t)link;
            SendToRelay(&kick);
            f_IsUp[link] = false;
        }
    }
    else if (f_Mode == LINK_MODE_RELAY_GUEST) {
        if (f_Relay != NULL) {
            enet_peer_disconnect_later(f_Relay, 0);
        }

        f_IsUp[link] = false;
        f_IsClosing[link] = true;
    }
    else if (f_Peers[link] != NULL) {
        enet_peer_disconnect_later(f_Peers[link], 0);
        f_IsClosing[link] = true;
    }
}

void FlushNetLinks(void) {
    if (f_Host != NULL) {
        enet_host_flush(f_Host);
    }
}

static bool IsAnyPeerConnected(void) {
    int link;

    if (f_Relay != NULL) {
        return true;
    }

    for (link = 0; link < NET_LINK_MAX; link++) {
        if (f_Peers[link] != NULL) {
            return true;
        }
    }

    return false;
}

void StopNetLinks(void) {
    if (f_Received != NULL) {
        enet_packet_destroy(f_Received);
        f_Received = NULL;
    }

    if (f_Host != NULL) {
        const Uint64 deadline = SDL_GetTicks() + CLOSE_TIMEOUT_MS;
        int link;

        if (f_Relay != NULL) {
            enet_peer_disconnect_later(f_Relay, 0);
        }

        for (link = 0; link < NET_LINK_MAX; link++) {
            if (f_Peers[link] != NULL) {
                enet_peer_disconnect_later(f_Peers[link], 0);
            }
        }

        // Lets the others hear of it, rather than wait to time out
        while (IsAnyPeerConnected() && SDL_GetTicks() < deadline) {
            ENetEvent network;

            if (enet_host_service(f_Host, &network, CLOSE_SLICE_MS) <= 0) {
                continue;
            }

            if (network.type == ENET_EVENT_TYPE_RECEIVE) {
                enet_packet_destroy(network.packet);
            }
            else if (network.type == ENET_EVENT_TYPE_DISCONNECT) {
                if (network.peer == f_Relay) {
                    f_Relay = NULL;
                }

                link = FindPeerLink(network.peer);
                if (link >= 0) {
                    f_Peers[link] = NULL;
                }
            }
        }

        enet_host_destroy(f_Host);
        f_Host = NULL;
    }

    if (f_IsStarted) {
        enet_deinitialize();
        f_IsStarted = false;
    }

    f_Mode = LINK_MODE_NONE;
    f_Relay = NULL;
    SDL_zeroa(f_Peers);
    SDL_zeroa(f_IsUp);
    SDL_zeroa(f_IsClosing);
    f_QueueCount = 0;
}

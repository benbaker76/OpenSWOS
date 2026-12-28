#include "User.h"
#include "Message.h"
#include "Connections.h"
#include "Sender.h"
#include "Utils.h"

User::User(ENetPeer* peer, IConnections* connections) :
    m_peer(peer),
    m_connections(connections)
{
    ChangeState <WatingForVersionState>(this);    
}

User::~User()
{
    // tell connections
}
void User::DisconnectUser(const std::string& reason)
{
    std::cout << "Kick user off: user " << reason << "\n";
    SendInfoMessage(reason);
    ChangeState<KickedOffState>();
    enet_peer_disconnect_later(m_peer, 0);
}

void User::OnMessage(const Message& msg) {
    m_fsm.ReceiveMessage(msg);
}

void User::SendInfoMessage(const std::string& msg) const{
    Message::Make(MessageType::Info, msg).OnData(SendTo(m_peer));
}

bool User::TrySetNameAndLogIn(const std::string& name, const std::string& userData)
{
    if (!m_connections->VerifyName(name))
    {
        DisconnectUser("Username already in use");
        return false;
    }
    std::string msg = std::string("User logged in ok, your name is ") + name
        + "\nyour external IP is " + ToReadableString(m_peer->address);
    if(m_localIPs.size()==1)
        msg += "\nyour local IP is " + ToReadableString(m_localIPs[0]) + "\n";
    else
    {
        msg += "\nyour local IPs are ";
        for(auto ip : m_localIPs)
            msg += ToReadableString(ip) + " ";
    }
    SendInfoMessage(msg);
    m_name = name;
    m_data = userData;
    std::cout << ToReadableString(m_peer->address) << " is called " << m_name << "user data length " << m_data.size()<< "\n";
    Message::Make(MessageType::Login, m_name).OnData(SendTo(Peer()));
    m_connections->BroadcastMessage(Message::Make(MessageType::Info, "Player connected"));
 

    return true;
}

bool User::TrySetLocaIPAddress(const std::string& data)
{
    bool ok = true;
    auto strings = stringSplit(data, ',');
    std::cout << "User has " << strings.size() << " local IP address(es): ";
    m_localIPs.resize(strings.size());
    for (int i = 0; i < strings.size(); i++) {
        ok &= TryParseIPAddress(strings[i], m_localIPs[i]);
        std::cout << ToReadableString(m_localIPs[i]) << ", ";
    }
    std::cout << "\n";
    return ok;
}

bool User::TrySetVersion(const std::string& version)
{
    if (version.length() == 0)
    {
        DisconnectUser("Invalid version");
        return false;
    }

    m_version = version;
    return true;
}


bool User::CreateGame(const std::string& data)
{
    try
    {
        /* OpenSWOS: ">= 2", not "== 2". Upstream's own client
         * (ServerConnection::CreateGame) sends "<min>,<max>," followed by an
         * open-game data blob, and this rejected it -- and a rejected CREATE
         * DISCONNECTS the user, so the client SWOS 2020 ships could not host
         * against this server at all (scripts/matchmaker_interop_test.sh,
         * round 3). The blob is accepted and ignored: nothing here stores it,
         * so the open-games list keeps the old format both clients parse.
         * Except ours, a third field of at most 32 of A-Z 0-9 /: what the host says of
         * its game (src/p2p_link.c P2PLink_GameTag), listed to clients that ask for it. */
        auto s = stringSplit(data,',');
        if (s.size() < 2)
            throw std::exception();
        int min_players = std::stoi(s[0]);
        int max_players = std::stoi(s[1]);
        
        std::string about;
        if (s.size() == 3 && s[2].size() <= 32 &&
            s[2].find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/") == std::string::npos)
            about = s[2];

        if (m_connections->OpenGame(this, min_players, max_players, about))
        {
            Message::Make(MessageType::Create,Name()).OnData(SendTo(Peer()));
            m_connections->BroadcastMessage(Message::Make(MessageType::Info, "New Game created"));
            m_connections->BroadcastOpenGames();
            return true;
        }
        return false;
    }
    catch (...)
    {
        DisconnectUser("Create game message should be format: <CREATE:M,N> M-min num playes, N-max numplayers");
        return false;
    }
}
void User::Eject(const std::string& data)
{
    m_connections->Eject(this, data);
}

void User::Approve(const std::string& data)
{
    if (m_connections->Approve(this, data))
        Message::Make(MessageType::Approve, data).OnData(SendTo(m_peer));
}
bool User::RequestToJoin(const std::string& data)
{
    auto creatorName = data;
    return m_connections->RequestToJoin(this,creatorName);
}
bool User::LeaveGame(const std::string& data)
{
    data;
    m_connections->RemoveUserFromAnyGames(this);
    return true;
}

bool User::TryStartGame()
{
    return m_connections->StartGame(this);
}
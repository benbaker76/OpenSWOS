#pragma once
#include <vector>
#include <string>
#include <set>
class User;

class Game
{
public:
	Game(User* creator, int minPlayers, int maxPlayers) : m_creator(creator), m_minPlayers(minPlayers),m_maxPlayers(maxPlayers) {};
	// OpenSWOS: what the host says of its game (CREATE's third field), for the open-games list.
	void SetAbout(const std::string& about) { m_about = about; }
	const std::string& About() const { return m_about; }
	void KillGame();
	bool WasCreatedBy(const std::string& name) const;
	 User* CreatedBy() const { return m_creator; }
	bool WasCreatedBy(const User* user) const;
	bool RemoveJoinedOrPending( User* user) ;
	bool RequestUserJoin(User* user);
	bool Approve(const std::string& name);
	void SendInfoToAll() const;
	bool CanStart() const;
	std::string ShortInfo() const;
	User* FirstJoiner() { return *m_joined.begin(); }
private:
	std::string FullInfo() const;
	User* m_creator;
	std::string m_about;
	std::set< User*> m_joined;
	std::set< User*> m_pending;
	int m_maxPlayers;
	int m_minPlayers;
};
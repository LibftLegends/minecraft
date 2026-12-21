#ifndef PLAYER_ROSTER_HPP
# define PLAYER_ROSTER_HPP

# include <cstddef>
# include <cstdint>

/*
 * Who is in the game: the local player first, then everyone else in the order
 * they joined, each with their name and ping. The network layer feeds it with
 * joins, leaves and ping updates; the overlay draws it. Pure data, so it is
 * validated without a window.
 */
struct RosterEntry
{
	uint32_t id;
	char name[24];
	int32_t ping_ms;
	bool local;
};

class PlayerRoster
{
  public:
	static constexpr std::size_t MAXIMUM_PLAYERS = 16;
	static constexpr std::size_t LINE_LENGTH = 40;

	PlayerRoster();
	PlayerRoster(const PlayerRoster &other);
	~PlayerRoster();
	PlayerRoster &operator=(const PlayerRoster &other);

	/* Starts a fresh roster holding only the local player. */
	void reset(const char *local_name);
	/* Adds a remote player, or renames and re-pings one already present.
	 * False when the roster is full or the id is the local player's. */
	bool add(uint32_t id, const char *name, int32_t ping_ms);
	bool remove(uint32_t id);
	bool update_ping(uint32_t id, int32_t ping_ms);
	std::size_t count() const;
	const RosterEntry &entry(std::size_t index) const;
	/* "NAME  42 MS" style lines for the overlay: a header with the count,
	 * then one line per player (the local one marked). Returns the number of
	 * lines written, at most `maximum_lines`. */
	std::size_t format_lines(char lines[][LINE_LENGTH], std::size_t maximum_lines) const;

  private:
	RosterEntry _entries[MAXIMUM_PLAYERS];
	std::size_t _count;
	uint32_t _next_local_id;

	int find(uint32_t id) const;
};

#endif

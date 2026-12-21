#include "PlayerRoster.hpp"
#include <cstdio>
#include <cstring>

PlayerRoster::PlayerRoster() : _count(0U), _next_local_id(0U)
{
	reset("PLAYER");
}

PlayerRoster::PlayerRoster(const PlayerRoster &other) : _count(0U), _next_local_id(0U)
{
	*this = other;
}

PlayerRoster::~PlayerRoster()
{
}

PlayerRoster &PlayerRoster::operator=(const PlayerRoster &other)
{
	if (this != &other)
	{
		for (std::size_t index = 0; index < MAXIMUM_PLAYERS; ++index)
			_entries[index] = other._entries[index];
		_count = other._count;
		_next_local_id = other._next_local_id;
	}
	return (*this);
}

void PlayerRoster::reset(const char *local_name)
{
	std::memset(_entries, 0, sizeof(_entries));
	_entries[0].id = 0U;
	_entries[0].ping_ms = 0;
	_entries[0].local = true;
	std::snprintf(_entries[0].name, sizeof(_entries[0].name), "%s",
		local_name != nullptr && local_name[0] != '\0' ? local_name : "PLAYER");
	_count = 1U;
}

int PlayerRoster::find(uint32_t id) const
{
	for (std::size_t index = 0; index < _count; ++index)
		if (_entries[index].id == id)
			return (static_cast<int>(index));
	return (-1);
}

bool PlayerRoster::add(uint32_t id, const char *name, int32_t ping_ms)
{
	const int existing = find(id);

	if (id == _entries[0].id && _entries[0].local)
		return (false);
	if (existing >= 0)
	{
		std::snprintf(_entries[existing].name, sizeof(_entries[existing].name), "%s",
			name != nullptr ? name : "");
		_entries[existing].ping_ms = ping_ms;
		return (true);
	}
	if (_count >= MAXIMUM_PLAYERS)
		return (false);
	_entries[_count].id = id;
	_entries[_count].ping_ms = ping_ms;
	_entries[_count].local = false;
	std::snprintf(_entries[_count].name, sizeof(_entries[_count].name), "%s",
		name != nullptr && name[0] != '\0' ? name : "PLAYER");
	++_count;
	return (true);
}

bool PlayerRoster::remove(uint32_t id)
{
	const int existing = find(id);

	/* The local player cannot leave their own list. */
	if (existing <= 0)
		return (false);
	for (std::size_t index = static_cast<std::size_t>(existing); index + 1U < _count; ++index)
		_entries[index] = _entries[index + 1U];
	--_count;
	std::memset(&_entries[_count], 0, sizeof(RosterEntry));
	return (true);
}

bool PlayerRoster::update_ping(uint32_t id, int32_t ping_ms)
{
	const int existing = find(id);

	if (existing < 0)
		return (false);
	_entries[existing].ping_ms = ping_ms;
	return (true);
}

std::size_t PlayerRoster::count() const
{
	return (_count);
}

const RosterEntry &PlayerRoster::entry(std::size_t index) const
{
	return (_entries[index < _count ? index : 0U]);
}

std::size_t PlayerRoster::format_lines(char lines[][LINE_LENGTH], std::size_t maximum_lines) const
{
	std::size_t written = 0;

	if (maximum_lines == 0U)
		return (0U);
	std::snprintf(lines[written++], LINE_LENGTH, "PLAYERS  %zu/%zu", _count,
		MAXIMUM_PLAYERS);
	for (std::size_t index = 0; index < _count && written < maximum_lines; ++index)
	{
		if (_entries[index].local)
			std::snprintf(lines[written], LINE_LENGTH, "%s (YOU)", _entries[index].name);
		else
			std::snprintf(lines[written], LINE_LENGTH, "%s  %d MS", _entries[index].name,
				_entries[index].ping_ms);
		++written;
	}
	return (written);
}

#include "../entities/WorldItemStore.hpp"
#include "../hud/HudCanvas.hpp"
#include "../inventory/MinecraftItemCatalog.hpp"
#include "../../Libft/Modules/Voxel/voxel_mesh.hpp"
#include "../../Libft/Modules/Voxel/voxel_api.hpp"
#include "../../src/gpur/GpuEntityRenderer.hpp"
#include "../../src/entities/ProjectileClock.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace
{
	static const double RENDER_RADIUS = 96.0;
	static const std::size_t MAXIMUM_VISIBLE_ENTITIES = 128U;
}

GpuEntityRenderer::GpuEntityRenderer() : _vao(0), _vbo(0), _u_mvp(-1),
	_capacity_bytes(0)
{
}

GpuEntityRenderer::GpuEntityRenderer(const GpuEntityRenderer &other) : _vao(0),
	_vbo(0), _u_mvp(-1), _capacity_bytes(0)
{
	(void)other;
}

GpuEntityRenderer::~GpuEntityRenderer()
{
	destroy();
}

GpuEntityRenderer &GpuEntityRenderer::operator=(const GpuEntityRenderer &other)
{
	(void)other;
	return (*this);
}

bool GpuEntityRenderer::initialize(const std::string &shader_dir)
{
	const std::string vert_path = shader_dir + "entity.vert.glsl";
	const std::string frag_path = shader_dir + "entity.frag.glsl";
	const std::string vert = GlslLoader::load(vert_path.c_str());
	const std::string frag = GlslLoader::load(frag_path.c_str());

	destroy();
	if (vert.empty() || frag.empty())
		return (false);
	if (_shader.initialize(vert.c_str(), frag.c_str()) != FT_ERR_SUCCESS)
		return (false);
	_u_mvp = _shader.uniform("u_mvp");
	_u_fog_color = _shader.uniform("u_fog_color");
	_u_fog_range = _shader.uniform("u_fog_range");
	glGenVertexArrays(1, &_vao);
	glGenBuffers(1, &_vbo);
	glBindVertexArray(_vao);
	glBindBuffer(GL_ARRAY_BUFFER, _vbo);
	glBufferData(GL_ARRAY_BUFFER, 0, nullptr, GL_DYNAMIC_DRAW);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
		static_cast<GLsizei>(sizeof(EntityModelVertex)),
		nullptr);
	static_assert(offsetof(EntityModelVertex, position) == 0,
		"position must stay the first attribute");
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE,
		static_cast<GLsizei>(sizeof(EntityModelVertex)),
		reinterpret_cast<const void *>(offsetof(EntityModelVertex, color)));
	glEnableVertexAttribArray(1);
	glBindVertexArray(0);
	_capacity_bytes = 0;
	return (true);
}

void GpuEntityRenderer::destroy()
{
	(void)_shader.destroy();
	if (_vao != 0)
	{
		glDeleteVertexArrays(1, &_vao);
		_vao = 0;
	}
	if (_vbo != 0)
	{
		glDeleteBuffers(1, &_vbo);
		_vbo = 0;
	}
	_capacity_bytes = 0;
	_vertices.clear();
}

void GpuEntityRenderer::render(const Camera &camera, const World &world,
	const float *mvp, const FogParameters &fog, const WorldItemRenderQuery *drops)
{
	const WorldEntityStore *store = world.entity_store();
	std::vector<WorldEntitySnapshot> snapshots;
	const double time_seconds = std::chrono::duration<double>(
		std::chrono::steady_clock::now().time_since_epoch()).count();
	std::size_t bytes;

	if (_vao == 0)
		return ;
	_vertices.clear();
	if (store != nullptr && store->query_radius(camera.x, camera.y, camera.z,
			RENDER_RADIUS, MAXIMUM_VISIBLE_ENTITIES, snapshots) != FT_ERR_SUCCESS)
		snapshots.clear();
	for (auto &entry : _hurt)
		entry.second.seen = false;
	for (std::size_t index = 0; index < snapshots.size(); ++index)
	{
		const EntityState &state = snapshots[index].state;
		uint8_t light_level = 15U;
		float brightness = 1.0f;
		float hurt = 0.0f;

		{
			auto found = _hurt.find(state.id);
			if (found == _hurt.end())
				found = _hurt.emplace(state.id,
					HurtTrack{state.health, -1.0e9, true}).first;
			HurtTrack &track = found->second;
			if (state.health < track.health)
				track.hurt_at = time_seconds;
			track.health = state.health;
			track.seen = true;
			if (time_seconds - track.hurt_at < HURT_SECONDS)
				hurt = 1.0f;
		}

		if (!EntityModel::is_modelled(state.type))
			continue ;
		/* Never draw the camera's own body around the camera. */
		if (state.type == static_cast<uint32_t>(EntityState::Kind::PLAYER)
			&& std::hypot(state.position_x - camera.x, state.position_z - camera.z) < 0.8
			&& std::fabs(state.position_y + 1.0 - camera.y) < 2.0)
			continue ;
		/* Sample light at the mob's chest so cave mobs are dim. */
		if (world.light_level_at(static_cast<int32_t>(std::floor(state.position_x)),
				static_cast<int32_t>(std::floor(state.position_y + 1.0)),
				static_cast<int32_t>(std::floor(state.position_z)), &light_level))
			brightness = 0.3f + 0.7f * static_cast<float>(light_level) / 15.0f;
		if (state.type == static_cast<uint32_t>(EntityState::Kind::PROJECTILE))
		{
			/* Arrows move in steps; slide them along between the steps. */
			EntityState drawn = state;
			const double progress = ProjectileClock::progress();

			drawn.position_x += drawn.velocity_x * progress;
			drawn.position_y += drawn.velocity_y * progress;
			drawn.position_z += drawn.velocity_z * progress;
			EntityModel::build(_vertices, drawn, camera.x, camera.y, camera.z,
				time_seconds, brightness);
			continue ;
		}
		EntityModel::build(_vertices, state, camera.x, camera.y, camera.z,
			time_seconds, brightness, hurt);
	}
	this->build_dropped_items(camera, world, drops, time_seconds);
	/* Forget creatures that left the view so the table stays small. */
	for (auto entry = _hurt.begin(); entry != _hurt.end();)
	{
		if (!entry->second.seen)
			entry = _hurt.erase(entry);
		else
			++entry;
	}
	if (_vertices.empty())
		return ;
	bytes = _vertices.size() * sizeof(EntityModelVertex);
	_shader.use();
	glUniformMatrix4fv(_u_mvp, 1, GL_FALSE, mvp);
	glUniform3fv(_u_fog_color, 1, fog.color);
	glUniform2f(_u_fog_range, fog.start, fog.end);
	glBindVertexArray(_vao);
	glBindBuffer(GL_ARRAY_BUFFER, _vbo);
	if (bytes > _capacity_bytes)
	{
		glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(bytes),
			_vertices.data(), GL_DYNAMIC_DRAW);
		_capacity_bytes = bytes;
	}
	else
		glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(bytes),
			_vertices.data());
	/* The boxes are wound consistently, but limbs rotate; draw both faces. */
	glDisable(GL_CULL_FACE);
	glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(_vertices.size()));
	glEnable(GL_CULL_FACE);
	glBindVertexArray(0);
}

void GpuEntityRenderer::draw_on_top(const std::vector<EntityModelVertex> &vertices,
	const float *mvp)
{
	const std::size_t bytes = vertices.size() * sizeof(EntityModelVertex);

	if (_vao == 0 || vertices.empty())
		return ;
	_shader.use();
	glUniformMatrix4fv(_u_mvp, 1, GL_FALSE, mvp);
	/* No fog on something held in front of the eyes. */
	glUniform3f(_u_fog_color, 0.0f, 0.0f, 0.0f);
	glUniform2f(_u_fog_range, 1.0e9f, 2.0e9f);
	glClear(GL_DEPTH_BUFFER_BIT);
	glBindVertexArray(_vao);
	glBindBuffer(GL_ARRAY_BUFFER, _vbo);
	if (bytes > _capacity_bytes)
	{
		glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(bytes), vertices.data(),
			GL_DYNAMIC_DRAW);
		_capacity_bytes = bytes;
	}
	else
		glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(bytes),
			vertices.data());
	glDisable(GL_CULL_FACE);
	glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size()));
	glEnable(GL_CULL_FACE);
	glBindVertexArray(0);
}

void GpuEntityRenderer::build_dropped_items(const Camera &camera,
	const World &world, const WorldItemRenderQuery *drops, double time_seconds)
{
	/* `drops` comes from the renderer, which keeps it current each frame. */
	if (drops == nullptr || drops->count == 0U)
		return ;
	if (!_item_catalog)
	{
		std::unique_ptr<MinecraftItemCatalog> catalog(
			new (std::nothrow) MinecraftItemCatalog());
		if (!catalog || catalog->initialize() != FT_ERR_SUCCESS)
			return ;
		_item_catalog = std::move(catalog);
	}
	for (std::size_t index = 0; index < drops->count; ++index)
	{
		const WorldItemRenderPosition &item = drops->positions[index];
		const double dx = item.x - camera.x;
		const double dy = item.y - camera.y;
		const double dz = item.z - camera.z;
		uint32_t block_id = GAME_VOXEL_AIR_BLOCK;
		uint8_t light_level = 15U;
		float brightness = 1.0f;

		if (dx * dx + dy * dy + dz * dz
			> DROPPED_ITEM_RADIUS * DROPPED_ITEM_RADIUS)
			continue ;
		if (_item_catalog->resolve_display_block(item.item_id, &block_id)
				!= FT_ERR_SUCCESS)
			block_id = GAME_VOXEL_AIR_BLOCK;
		const bool cube = block_id != GAME_VOXEL_AIR_BLOCK
			&& voxel_block_is_cross_plant(block_id) != FT_TRUE;
		if (world.light_level_at(static_cast<int32_t>(std::floor(item.x)),
				static_cast<int32_t>(std::floor(item.y + 0.2)),
				static_cast<int32_t>(std::floor(item.z)), &light_level))
			brightness = 0.3f + 0.7f * static_cast<float>(light_level) / 15.0f;
		const double phase = static_cast<double>(item.entity_id % 97U) * 0.37;
		if (cube)
		{
			const uint32_t *faces[6];
			for (int face = 0; face < 6; ++face)
				faces[face] = HudCanvas::block_face_grid(block_id,
					static_cast<uint8_t>(face));
			EntityModel::build_dropped_item(_vertices, item.x, item.y, item.z,
				camera.x, camera.y, camera.z, time_seconds, brightness, faces,
				HudCanvas::FACE_GRID, phase);
			continue ;
		}
		auto icon = _item_icons.find(item.item_id);
		if (icon == _item_icons.end())
		{
			std::vector<uint32_t> pixels(16U * 16U, 0U);
			HudCanvas::draw_item_icon(pixels.data(), 16, 16, 0, 0,
				item.item_id, block_id);
			icon = _item_icons.emplace(item.item_id, std::move(pixels)).first;
		}
		EntityModel::build_dropped_sprite(_vertices, item.x, item.y, item.z,
			camera.x, camera.y, camera.z, time_seconds, brightness,
			icon->second.data(), phase);
	}
}

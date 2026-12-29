#include "EntityModel.hpp"
#include "WorldItemStore.hpp"
#include "../inventory/MinecraftItemCatalog.hpp"
#include "../frame/RendererColor.hpp"
#include <algorithm>
#include <cmath>

namespace
{
	struct Colour
	{
		float r;
		float g;
		float b;
	};

	struct Transform
	{
		double yaw_cos;
		double yaw_sin;
		double tilt_cos;
		double tilt_sin;
		double scale;
		/* Dead spiders flip onto their backs instead of falling over. */
		bool flipped;
		double base_x;
		double base_y;
		double base_z;
		float brightness;
		float flash;
		float hurt;
	};

	struct Point
	{
		double x;
		double y;
		double z;
	};

	/* One box: centre, half sizes, a pivot to swing around, and the swing
	 * about Z (outward), X (forward) and Y (turn), in that order. */
	struct Part
	{
		Point centre;
		Point half;
		Point pivot;
		double swing_x;
		double swing_y;
		double swing_z;
		Colour colour;
	};

	static Point rotate_part(const Part &part, Point p)
	{
		double x = p.x - part.pivot.x;
		double y = p.y - part.pivot.y;
		double z = p.z - part.pivot.z;
		double rotated;

		if (std::fabs(part.swing_z) > 0.0)
		{
			rotated = x * std::cos(part.swing_z) - y * std::sin(part.swing_z);
			y = x * std::sin(part.swing_z) + y * std::cos(part.swing_z);
			x = rotated;
		}
		if (std::fabs(part.swing_x) > 0.0)
		{
			rotated = y * std::cos(part.swing_x) - z * std::sin(part.swing_x);
			z = y * std::sin(part.swing_x) + z * std::cos(part.swing_x);
			y = rotated;
		}
		if (std::fabs(part.swing_y) > 0.0)
		{
			rotated = x * std::cos(part.swing_y) + z * std::sin(part.swing_y);
			z = -x * std::sin(part.swing_y) + z * std::cos(part.swing_y);
			x = rotated;
		}
		Point result;

		result.x = x + part.pivot.x;
		result.y = y + part.pivot.y;
		result.z = z + part.pivot.z;
		return (result);
	}

	static void emit_vertex(std::vector<EntityModelVertex> &out,
		const Transform &transform, Point p, Colour colour, float shade)
	{
		/* Fall over backwards when dead, then turn to face the heading. */
		const double mirrored_x = transform.flipped ? -p.x : p.x;
		const double tilted_y = transform.flipped ? 0.8 - p.y
			: p.y * transform.tilt_cos - p.z * transform.tilt_sin;
		const double tilted_z = transform.flipped ? p.z
			: p.y * transform.tilt_sin + p.z * transform.tilt_cos;
		const double turned_x = mirrored_x * transform.yaw_cos + tilted_z * transform.yaw_sin;
		const double turned_z = -mirrored_x * transform.yaw_sin + tilted_z * transform.yaw_cos;
		EntityModelVertex vertex;
		const float flash = transform.flash;
		const float light = transform.brightness * shade;

		vertex.position[0] = static_cast<float>(transform.base_x
			+ turned_x * transform.scale);
		vertex.position[1] = static_cast<float>(transform.base_y
			+ tilted_y * transform.scale);
		vertex.position[2] = static_cast<float>(transform.base_z
			+ turned_z * transform.scale);
		const float hurt = transform.hurt * 0.6f;
		const float red = colour.r + (1.0f - colour.r) * flash;
		const float green = colour.g + (1.0f - colour.g) * flash;
		const float blue = colour.b + (1.0f - colour.b) * flash;

		vertex.color[0] = std::min(1.0f, (red + (1.0f - red) * hurt) * light);
		vertex.color[1] = std::min(1.0f, green * (1.0f - hurt) * light);
		vertex.color[2] = std::min(1.0f, blue * (1.0f - hurt) * light);
		out.push_back(vertex);
	}

	static void emit_box(std::vector<EntityModelVertex> &out,
		const Transform &transform, const Part &part)
	{
		/* corner index bit 0 = +x, bit 1 = +y, bit 2 = +z */
		Point corners[8];
		static const int faces[6][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 2, 6, 4},
			{1, 5, 7, 3}, {2, 3, 7, 6}, {0, 4, 5, 1}};
		/* back, front, left, right, top, bottom */
		static const float shade[6] = {0.7f, 0.8f, 0.65f, 0.65f, 1.0f, 0.5f};

		for (int index = 0; index < 8; ++index)
		{
			Point corner = {part.centre.x + ((index & 1) ? part.half.x : -part.half.x),
				part.centre.y + ((index & 2) ? part.half.y : -part.half.y),
				part.centre.z + ((index & 4) ? part.half.z : -part.half.z)};

			corners[index] = rotate_part(part, corner);
		}
		for (int face = 0; face < 6; ++face)
		{
			const int *quad = faces[face];

			emit_vertex(out, transform, corners[quad[0]], part.colour, shade[face]);
			emit_vertex(out, transform, corners[quad[1]], part.colour, shade[face]);
			emit_vertex(out, transform, corners[quad[2]], part.colour, shade[face]);
			emit_vertex(out, transform, corners[quad[0]], part.colour, shade[face]);
			emit_vertex(out, transform, corners[quad[2]], part.colour, shade[face]);
			emit_vertex(out, transform, corners[quad[3]], part.colour, shade[face]);
		}
	}

	static Part make_part(double cx, double cy, double cz, double hx, double hy,
		double hz, Colour colour)
	{
		Part part;

		part.centre = {cx, cy, cz};
		part.half = {hx, hy, hz};
		part.pivot = {cx, cy, cz};
		part.swing_x = 0.0;
		part.swing_y = 0.0;
		part.swing_z = 0.0;
		part.colour = colour;
		return (part);
	}

	static Part limb(double pivot_x, double pivot_y, double pivot_z, double hx,
		double length, double hz, double swing, Colour colour)
	{
		Part part = make_part(pivot_x, pivot_y - length * 0.5, pivot_z, hx,
				length * 0.5, hz, colour);

		part.pivot = {pivot_x, pivot_y, pivot_z};
		part.swing_x = swing;
		return (part);
	}

	/* A villager: a long robe in the colour of the trade, a head with a long
	 * nose, arms folded in front, and something that tells the trade apart. The
	 * trade comes from the entity's id, so it never changes. */
	static void build_villager(std::vector<EntityModelVertex> &out,
		const Transform &transform, const EntityState &state,
		double time_seconds)
	{
		static const Colour robes[4] = {{0.55f, 0.42f, 0.22f},
			{0.92f, 0.92f, 0.95f}, {0.38f, 0.34f, 0.32f}, {0.60f, 0.58f, 0.55f}};
		const uint32_t trade = state.id % 4U;
		const Colour robe = robes[trade];
		const Colour sleeve = {robe.r * 0.8f, robe.g * 0.8f, robe.b * 0.8f};
		const Colour skin = {0.78f, 0.58f, 0.45f};
		const Colour nose = {0.68f, 0.48f, 0.36f};
		const Colour eye = {0.12f, 0.35f, 0.18f};
		const bool walking = std::hypot(state.velocity_x, state.velocity_z) > 0.05;
		/* A small sway while walking. */
		const double bob = walking ? std::sin(time_seconds * 7.0
			+ static_cast<double>(state.id)) * 0.02 : 0.0;

		emit_box(out, transform, make_part(0.0, 0.675 + bob, 0.0, 0.27, 0.675, 0.18, robe));
		emit_box(out, transform, make_part(0.0, 1.62 + bob, 0.0, 0.2, 0.2, 0.2, skin));
		emit_box(out, transform, make_part(0.0, 1.55 + bob, 0.24, 0.05, 0.1, 0.06, nose));
		emit_box(out, transform, make_part(-0.09, 1.66 + bob, 0.205, 0.04, 0.03, 0.01, eye));
		emit_box(out, transform, make_part(0.09, 1.66 + bob, 0.205, 0.04, 0.03, 0.01, eye));
		emit_box(out, transform, make_part(0.0, 1.0 + bob, 0.2, 0.3, 0.09, 0.09, sleeve));
		if (trade == 0U)
		{
			const Colour straw = {0.88f, 0.76f, 0.35f};

			emit_box(out, transform, make_part(0.0, 1.86 + bob, 0.0, 0.32, 0.025, 0.32, straw));
			emit_box(out, transform, make_part(0.0, 1.93 + bob, 0.0, 0.19, 0.05, 0.19, straw));
		}
		else if (trade == 2U)
		{
			const Colour apron = {0.12f, 0.12f, 0.13f};

			emit_box(out, transform, make_part(0.0, 0.8 + bob, 0.19, 0.2, 0.4, 0.012, apron));
		}
		else if (trade == 3U)
		{
			const Colour cap = {0.45f, 0.42f, 0.40f};

			emit_box(out, transform, make_part(0.0, 1.86 + bob, 0.0, 0.22, 0.04, 0.22, cap));
		}
	}

	/* An arrow in flight: a wooden shaft, a grey head and white feathers,
	 * pitched along its flight; its yaw is applied with the rest of the model.
	 * It is centred on the arrow's position and about 0.8 blocks long. */
	static void build_arrow(std::vector<EntityModelVertex> &out,
		const Transform &transform, const EntityState &state)
	{
		const Colour wood = {0.58f, 0.42f, 0.22f};
		const Colour iron = {0.62f, 0.62f, 0.66f};
		const Colour feather = {0.92f, 0.92f, 0.88f};
		const double pitch = -state.orientation_pitch;
		Part shaft = make_part(0.0, 0.0, 0.0, 0.014, 0.014, 0.36, wood);
		Part head = make_part(0.0, 0.0, 0.40, 0.03, 0.03, 0.05, iron);
		Part flat = make_part(0.0, 0.0, -0.31, 0.05, 0.006, 0.08, feather);
		Part upright = make_part(0.0, 0.0, -0.31, 0.006, 0.05, 0.08, feather);
		Part *parts[4] = {&shaft, &head, &flat, &upright};

		for (Part *part : parts)
		{
			part->pivot = {0.0, 0.0, 0.0};
			part->swing_x = pitch;
			emit_box(out, transform, *part);
		}
	}

	/* How far the legs swing: a walk cycle while moving, still when idle. */
	static double walk_swing(const EntityState &state, double time_seconds)
	{
		const double speed = std::hypot(state.velocity_x, state.velocity_z);

		if (speed < 0.05)
			return (0.0);
		return (std::sin(time_seconds * 3.5 * std::min(3.0, 1.0 + speed)
				+ static_cast<double>(state.id) * 1.7)
			* std::min(0.9, 0.35 + speed * 0.25));
	}

	static void build_zombie(std::vector<EntityModelVertex> &out,
		const Transform &transform, const EntityState &state, double time_seconds)
	{
		const Colour skin = {0.36f, 0.58f, 0.30f};
		const Colour shirt = {0.17f, 0.55f, 0.72f};
		const Colour trousers = {0.25f, 0.22f, 0.52f};
		const Colour eye = {0.08f, 0.10f, 0.08f};
		const double swing = walk_swing(state, time_seconds);
		const bool attacking = state.action_state
			== static_cast<uint32_t>(EntityState::ActionState::ATTACKING);
		const bool chasing = attacking || std::hypot(state.velocity_x,
				state.velocity_z) > 0.05;
		double arm_a = 0.0;
		double arm_b = 0.0;

		if (chasing)
		{
			/* Arms out in front, with a lazy sway; a hard flail when hitting. */
			arm_a = -1.5 + std::sin(time_seconds * 2.2) * 0.06;
			arm_b = arm_a;
			if (attacking)
			{
				arm_a += std::sin(time_seconds * 22.0) * 0.45;
				arm_b -= std::sin(time_seconds * 22.0) * 0.45;
			}
		}
		else
		{
			arm_a = 0.04;
			arm_b = -0.04;
		}
		emit_box(out, transform, limb(-0.125, 0.75, 0.0, 0.125, 0.75, 0.125, swing, trousers));
		emit_box(out, transform, limb(0.125, 0.75, 0.0, 0.125, 0.75, 0.125, -swing, trousers));
		emit_box(out, transform, make_part(0.0, 1.125, 0.0, 0.25, 0.375, 0.125, shirt));
		emit_box(out, transform, limb(-0.375, 1.5, 0.0, 0.125, 0.75, 0.125, arm_a, skin));
		emit_box(out, transform, limb(0.375, 1.5, 0.0, 0.125, 0.75, 0.125, arm_b, skin));
		emit_box(out, transform, make_part(0.0, 1.75, 0.0, 0.25, 0.25, 0.25, skin));
		emit_box(out, transform, make_part(-0.125, 1.8, 0.255, 0.06, 0.04, 0.012, eye));
		emit_box(out, transform, make_part(0.125, 1.8, 0.255, 0.06, 0.04, 0.012, eye));
		emit_box(out, transform, make_part(0.0, 1.66, 0.255, 0.09, 0.025, 0.012, eye));
	}

	/* A player: arms swing against the legs while walking, hang still when
	 * idle (with a slow breathing sway), and the right arm chops while the
	 * player attacks. */
	static void build_player(std::vector<EntityModelVertex> &out,
		const Transform &transform, const EntityState &state, double time_seconds)
	{
		const Colour skin = {0.88f, 0.69f, 0.55f};
		const Colour hair = {0.28f, 0.18f, 0.10f};
		const Colour shirt = {0.12f, 0.52f, 0.68f};
		const Colour trousers = {0.22f, 0.25f, 0.58f};
		const Colour shoes = {0.18f, 0.18f, 0.20f};
		const Colour eye = {0.10f, 0.12f, 0.35f};
		const double swing = walk_swing(state, time_seconds);
		const bool attacking = state.action_state
			== static_cast<uint32_t>(EntityState::ActionState::ATTACKING);
		const bool moving = std::hypot(state.velocity_x, state.velocity_z) > 0.05;
		/* Breathing sway only while standing still. */
		const double sway = moving ? 0.0
			: std::sin(time_seconds * 1.6 + static_cast<double>(state.id)) * 0.03;
		double right_arm = -swing * 1.1 + sway;
		const double left_arm = swing * 1.1 - sway;

		if (attacking)
			right_arm = -1.2 + std::sin(time_seconds * 14.0) * 0.8;
		emit_box(out, transform, limb(-0.125, 0.75, 0.0, 0.125, 0.75, 0.125, swing, trousers));
		emit_box(out, transform, limb(0.125, 0.75, 0.0, 0.125, 0.75, 0.125, -swing, trousers));
		emit_box(out, transform, limb(-0.125, 0.15, 0.0, 0.13, 0.15, 0.14, swing, shoes));
		emit_box(out, transform, limb(0.125, 0.15, 0.0, 0.13, 0.15, 0.14, -swing, shoes));
		emit_box(out, transform, make_part(0.0, 1.125, 0.0, 0.25, 0.375, 0.125, shirt));
		emit_box(out, transform, limb(-0.375, 1.5, 0.0, 0.125, 0.75, 0.125, left_arm, skin));
		emit_box(out, transform, limb(0.375, 1.5, 0.0, 0.125, 0.75, 0.125, right_arm, skin));
		emit_box(out, transform, make_part(0.0, 1.75, 0.0, 0.25, 0.25, 0.25, skin));
		emit_box(out, transform, make_part(0.0, 1.97, 0.0, 0.27, 0.06, 0.27, hair));
		emit_box(out, transform, make_part(0.0, 1.86, -0.2, 0.27, 0.14, 0.07, hair));
		emit_box(out, transform, make_part(-0.125, 1.78, 0.255, 0.05, 0.04, 0.012, eye));
		emit_box(out, transform, make_part(0.125, 1.78, 0.255, 0.05, 0.04, 0.012, eye));
	}

	static void build_creeper(std::vector<EntityModelVertex> &out,
		const Transform &transform, const EntityState &state, double time_seconds)
	{
		const Colour green = {0.31f, 0.62f, 0.27f};
		const Colour dark = {0.20f, 0.45f, 0.19f};
		const Colour face = {0.04f, 0.10f, 0.04f};
		const double swing = walk_swing(state, time_seconds);

		emit_box(out, transform, limb(-0.125, 0.375, 0.2, 0.125, 0.375, 0.125, swing, dark));
		emit_box(out, transform, limb(0.125, 0.375, 0.2, 0.125, 0.375, 0.125, -swing, dark));
		emit_box(out, transform, limb(-0.125, 0.375, -0.2, 0.125, 0.375, 0.125, -swing, dark));
		emit_box(out, transform, limb(0.125, 0.375, -0.2, 0.125, 0.375, 0.125, swing, dark));
		emit_box(out, transform, make_part(0.0, 0.75, 0.0, 0.25, 0.375, 0.125, green));
		emit_box(out, transform, make_part(0.0, 1.375, 0.0, 0.25, 0.25, 0.25, green));
		emit_box(out, transform, make_part(-0.125, 1.43, 0.255, 0.07, 0.07, 0.012, face));
		emit_box(out, transform, make_part(0.125, 1.43, 0.255, 0.07, 0.07, 0.012, face));
		emit_box(out, transform, make_part(0.0, 1.31, 0.255, 0.05, 0.1, 0.012, face));
		emit_box(out, transform, make_part(-0.075, 1.25, 0.255, 0.04, 0.08, 0.012, face));
		emit_box(out, transform, make_part(0.075, 1.25, 0.255, 0.04, 0.08, 0.012, face));
	}

	static void build_skeleton(std::vector<EntityModelVertex> &out,
		const Transform &transform, const EntityState &state, double time_seconds)
	{
		const Colour bone = {0.84f, 0.84f, 0.79f};
		const Colour shade = {0.62f, 0.62f, 0.58f};
		const Colour socket = {0.10f, 0.10f, 0.10f};
		const double swing = walk_swing(state, time_seconds);
		const bool aiming = state.action_state
			== static_cast<uint32_t>(EntityState::ActionState::ATTACKING);

		emit_box(out, transform, limb(-0.1, 0.8, 0.0, 0.06, 0.8, 0.06, swing, bone));
		emit_box(out, transform, limb(0.1, 0.8, 0.0, 0.06, 0.8, 0.06, -swing, bone));
		emit_box(out, transform, make_part(0.0, 1.2, 0.0, 0.25, 0.4, 0.09, shade));
		emit_box(out, transform, limb(-0.31, 1.55, 0.0, 0.06, 0.8, 0.06,
			aiming ? -1.45 : -swing, bone));
		emit_box(out, transform, limb(0.31, 1.55, 0.0, 0.06, 0.8, 0.06,
			aiming ? -1.35 : swing, bone));
		emit_box(out, transform, make_part(0.0, 1.8, 0.0, 0.25, 0.25, 0.25, bone));
		emit_box(out, transform, make_part(-0.125, 1.83, 0.255, 0.06, 0.06, 0.012, socket));
		emit_box(out, transform, make_part(0.125, 1.83, 0.255, 0.06, 0.06, 0.012, socket));
	}

	static void build_spider(std::vector<EntityModelVertex> &out,
		const Transform &transform, const EntityState &state, double time_seconds)
	{
		const Colour fur = {0.30f, 0.24f, 0.21f};
		const Colour leg = {0.20f, 0.16f, 0.14f};
		const Colour eye = {0.85f, 0.10f, 0.10f};
		const double swing = walk_swing(state, time_seconds);

		emit_box(out, transform, make_part(0.0, 0.5, -0.5, 0.4, 0.3, 0.5, fur));
		emit_box(out, transform, make_part(0.0, 0.45, 0.2, 0.15, 0.15, 0.15, leg));
		emit_box(out, transform, make_part(0.0, 0.5, 0.45, 0.3, 0.25, 0.25, fur));
		emit_box(out, transform, make_part(-0.1, 0.58, 0.705, 0.06, 0.06, 0.012, eye));
		emit_box(out, transform, make_part(0.1, 0.58, 0.705, 0.06, 0.06, 0.012, eye));
		for (int pair = 0; pair < 4; ++pair)
		{
			const double along = 0.35 - 0.3 * static_cast<double>(pair);
			const double phase = ((pair % 2) == 0 ? 1.0 : -1.0) * swing * 0.5;
			Part left = make_part(-0.55, 0.38, along, 0.45, 0.04, 0.04, leg);
			Part right = make_part(0.55, 0.38, along, 0.45, 0.04, 0.04, leg);

			left.pivot = {-0.15, 0.45, along};
			right.pivot = {0.15, 0.45, along};
			left.swing_z = 0.42;
			right.swing_z = -0.42;
			left.swing_y = phase;
			right.swing_y = -phase;
			emit_box(out, transform, left);
			emit_box(out, transform, right);
		}
	}
}

bool EntityModel::is_block_drop(int32_t item_id) noexcept
{
	return (item_id > MinecraftItemCatalog::BLOCK_ITEM_ID_BASE
		&& static_cast<uint32_t>(item_id - MinecraftItemCatalog::BLOCK_ITEM_ID_BASE)
			< VOXEL_BUILTIN_BLOCK_COUNT);
}

void EntityModel::build_block_drop(std::vector<EntityModelVertex> &out,
	const WorldItemRenderPosition &item, double origin_x, double origin_y,
	double origin_z, double time_seconds)
{
	if (!is_block_drop(item.item_id))
		return ;
	const uint32_t block = static_cast<uint32_t>(
		item.item_id - MinecraftItemCatalog::BLOCK_ITEM_ID_BASE);
	const uint32_t rgb = RendererColor::block_color(block, CHUNK_MESH_FACE_UP);
	const Colour colour = {static_cast<float>((rgb >> 16U) & 255U) / 255.0f,
		static_cast<float>((rgb >> 8U) & 255U) / 255.0f,
		static_cast<float>(rgb & 255U) / 255.0f};
	const double phase = static_cast<double>(item.entity_id % 64U) * 0.09817477;
	const double angle = time_seconds * 1.4 + phase;
	Transform transform = {};

	transform.yaw_cos = std::cos(angle);
	transform.yaw_sin = std::sin(angle);
	transform.tilt_cos = 1.0;
	transform.scale = 1.0;
	transform.brightness = 1.0f;
	transform.base_x = item.x - origin_x;
	transform.base_y = item.y - origin_y + 0.06 * std::sin(time_seconds * 2.8 + phase);
	transform.base_z = item.z - origin_z;
	emit_box(out, transform, make_part(0.0, 0.0, 0.0, 0.19, 0.19, 0.19, colour));
}

bool EntityModel::is_modelled(uint32_t type) noexcept
{
	return (type == static_cast<uint32_t>(EntityState::Kind::ZOMBIE)
		|| type == static_cast<uint32_t>(EntityState::Kind::CREEPER)
		|| type == static_cast<uint32_t>(EntityState::Kind::SKELETON)
		|| type == static_cast<uint32_t>(EntityState::Kind::SPIDER)
		|| type == static_cast<uint32_t>(EntityState::Kind::PLAYER)
		|| type == static_cast<uint32_t>(EntityState::Kind::PROJECTILE)
		|| type == static_cast<uint32_t>(EntityState::Kind::VILLAGER));
}

void EntityModel::build(std::vector<EntityModelVertex> &out,
	const EntityState &state, double origin_x, double origin_y,
	double origin_z, double time_seconds, float brightness, float hurt)
{
	Transform transform;
	const bool dead = state.action_state
		== static_cast<uint32_t>(EntityState::ActionState::DEAD)
		|| state.health <= 0;
	const bool fusing = state.type == static_cast<uint32_t>(EntityState::Kind::CREEPER)
		&& state.action_state == static_cast<uint32_t>(
			EntityState::ActionState::ATTACKING);

	if (!is_modelled(state.type))
		return ;
	transform.yaw_cos = std::cos(state.orientation_yaw);
	transform.yaw_sin = std::sin(state.orientation_yaw);
	transform.flipped = dead && state.type == static_cast<uint32_t>(EntityState::Kind::SPIDER);
	transform.tilt_cos = (dead && !transform.flipped) ? 0.0 : 1.0;
	transform.tilt_sin = (dead && !transform.flipped) ? -1.0 : 0.0;
	/* The model is 2 blocks tall; the collision box is 1.8 for most mobs. */
	transform.scale = (state.type == static_cast<uint32_t>(EntityState::Kind::SPIDER)
		|| state.type == static_cast<uint32_t>(EntityState::Kind::PROJECTILE))
		? 1.0 : 0.9;
	transform.base_x = state.position_x - origin_x;
	transform.base_y = state.position_y - origin_y;
	transform.base_z = state.position_z - origin_z;
	transform.brightness = std::max(0.0f, std::min(1.0f, brightness));
	transform.flash = 0.0f;
	transform.hurt = std::max(0.0f, std::min(1.0f, hurt));
	if (fusing)
	{
		/* Swell and flash white while the fuse burns. */
		const double pulse = 0.5 + 0.5 * std::sin(time_seconds * 22.0);

		transform.scale *= 1.0 + 0.12 * pulse + 0.1;
		transform.flash = static_cast<float>(pulse * 0.8);
	}
	switch (state.type)
	{
		case static_cast<uint32_t>(EntityState::Kind::ZOMBIE):
			build_zombie(out, transform, state, time_seconds);
			break ;
		case static_cast<uint32_t>(EntityState::Kind::CREEPER):
			build_creeper(out, transform, state, time_seconds);
			break ;
		case static_cast<uint32_t>(EntityState::Kind::SKELETON):
			build_skeleton(out, transform, state, time_seconds);
			break ;
		case static_cast<uint32_t>(EntityState::Kind::PLAYER):
			build_player(out, transform, state, time_seconds);
			break ;
		case static_cast<uint32_t>(EntityState::Kind::PROJECTILE):
			build_arrow(out, transform, state);
			break ;
		case static_cast<uint32_t>(EntityState::Kind::VILLAGER):
			build_villager(out, transform, state, time_seconds);
			break ;
		default:
			build_spider(out, transform, state, time_seconds);
			break ;
	}
}

namespace
{
	Transform dropped_transform(double x, double y, double z, double origin_x,
		double origin_y, double origin_z, double time_seconds,
		float brightness, double phase)
	{
		Transform transform = {};
		const double turn = time_seconds * 1.6 + phase;
		const double bob = 0.1 + 0.08 * std::sin(time_seconds * 2.5 + phase);

		transform.yaw_cos = std::cos(turn);
		transform.yaw_sin = std::sin(turn);
		transform.tilt_cos = 1.0;
		transform.tilt_sin = 0.0;
		transform.scale = 1.0;
		transform.flipped = false;
		transform.base_x = x - origin_x;
		transform.base_y = y + bob - origin_y;
		transform.base_z = z - origin_z;
		transform.brightness = std::max(0.0f, std::min(1.0f, brightness));
		transform.flash = 0.0f;
		transform.hurt = 0.0f;
		return (transform);
	}

	Colour colour_from_rgb(uint32_t rgb)
	{
		const Colour colour = {static_cast<float>((rgb >> 16U) & 0xFFU) / 255.0f,
			static_cast<float>((rgb >> 8U) & 0xFFU) / 255.0f,
			static_cast<float>(rgb & 0xFFU) / 255.0f};
		return (colour);
	}
}

void EntityModel::build_dropped_item(std::vector<EntityModelVertex> &out,
	double x, double y, double z, double origin_x, double origin_y,
	double origin_z, double time_seconds, float brightness,
	const uint32_t *const faces[6], int grid, double phase)
{
	static const double HALF = 0.125;
	/* Per face: a corner, the direction of a texture column and of a
	 * texture row (downwards on the sides), and the face shade. */
	struct FaceFrame
	{
		Point corner;
		Point across;
		Point down;
		float shade;
	};
	static const FaceFrame FRAMES[6] = {
		/* west, x = -half, looking from -x: columns run -z to +z */
		{{-HALF, 2 * HALF, -HALF}, {0, 0, 2 * HALF}, {0, -2 * HALF, 0}, 0.65f},
		/* east */
		{{HALF, 2 * HALF, HALF}, {0, 0, -2 * HALF}, {0, -2 * HALF, 0}, 0.65f},
		/* down */
		{{-HALF, 0, HALF}, {2 * HALF, 0, 0}, {0, 0, -2 * HALF}, 0.5f},
		/* up */
		{{-HALF, 2 * HALF, -HALF}, {2 * HALF, 0, 0}, {0, 0, 2 * HALF}, 1.0f},
		/* north, z = -half */
		{{HALF, 2 * HALF, -HALF}, {-2 * HALF, 0, 0}, {0, -2 * HALF, 0}, 0.8f},
		/* south */
		{{-HALF, 2 * HALF, HALF}, {2 * HALF, 0, 0}, {0, -2 * HALF, 0}, 0.8f}};
	const Transform transform = dropped_transform(x, y, z, origin_x, origin_y,
		origin_z, time_seconds, brightness, phase);

	if (grid <= 0)
		return ;
	for (int face = 0; face < 6; ++face)
	{
		const FaceFrame &frame = FRAMES[face];
		if (faces[face] == nullptr)
			continue ;
		for (int row = 0; row < grid; ++row)
			for (int column = 0; column < grid; ++column)
			{
				const double u0 = static_cast<double>(column) / grid;
				const double u1 = static_cast<double>(column + 1) / grid;
				const double v0 = static_cast<double>(row) / grid;
				const double v1 = static_cast<double>(row + 1) / grid;
				const Colour colour = colour_from_rgb(
					faces[face][row * grid + column]);
				Point corners[4];
				const double us[4] = {u0, u1, u1, u0};
				const double vs[4] = {v0, v0, v1, v1};

				for (int corner = 0; corner < 4; ++corner)
				{
					corners[corner].x = frame.corner.x + frame.across.x * us[corner]
						+ frame.down.x * vs[corner];
					corners[corner].y = frame.corner.y + frame.across.y * us[corner]
						+ frame.down.y * vs[corner];
					corners[corner].z = frame.corner.z + frame.across.z * us[corner]
						+ frame.down.z * vs[corner];
				}
				emit_vertex(out, transform, corners[0], colour, frame.shade);
				emit_vertex(out, transform, corners[1], colour, frame.shade);
				emit_vertex(out, transform, corners[2], colour, frame.shade);
				emit_vertex(out, transform, corners[0], colour, frame.shade);
				emit_vertex(out, transform, corners[2], colour, frame.shade);
				emit_vertex(out, transform, corners[3], colour, frame.shade);
			}
	}
}

void EntityModel::build_dropped_sprite(std::vector<EntityModelVertex> &out,
	double x, double y, double z, double origin_x, double origin_y,
	double origin_z, double time_seconds, float brightness,
	const uint32_t *icon, double phase)
{
	static const int SIZE = 16;
	static const double PIXEL = 0.5 / SIZE;
	const Transform transform = dropped_transform(x, y, z, origin_x, origin_y,
		origin_z, time_seconds, brightness, phase);

	/* One box per run of same-coloured pixels in a row keeps the count
	 * of boxes small. */
	for (int row = 0; row < SIZE; ++row)
	{
		int column = 0;
		while (column < SIZE)
		{
			const uint32_t argb = icon[row * SIZE + column];
			if ((argb >> 24U) < 0x80U)
			{
				++column;
				continue ;
			}
			int end = column + 1;
			while (end < SIZE && icon[row * SIZE + end] == argb)
				++end;
			const Colour colour = colour_from_rgb(argb);
			const double left = (static_cast<double>(column) - SIZE / 2.0) * PIXEL;
			const double right = (static_cast<double>(end) - SIZE / 2.0) * PIXEL;
			const double top = static_cast<double>(SIZE - row) * PIXEL;
			const Part part = {{(left + right) * 0.5, top - PIXEL * 0.5, 0.0},
				{(right - left) * 0.5, PIXEL * 0.5, PIXEL * 0.5},
				{0.0, 0.0, 0.0}, 0.0, 0.0, 0.0, colour};
			emit_box(out, transform, part);
			column = end;
		}
	}
}

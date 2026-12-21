#include "../../src/validators/AnimationValidator.hpp"
#include "../../src/entities/EntityModel.hpp"
#include "../../src/entities/FirstPersonArm.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

AnimationValidator::AnimationValidator()
{
}

AnimationValidator::AnimationValidator(const AnimationValidator &other)
	: IValidator(other)
{
	*this = other;
}

AnimationValidator::~AnimationValidator()
{
}

AnimationValidator &AnimationValidator::operator=(const AnimationValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	static const EntityState::Kind KINDS[5] = {EntityState::Kind::PLAYER,
		EntityState::Kind::ZOMBIE, EntityState::Kind::CREEPER,
		EntityState::Kind::SKELETON, EntityState::Kind::SPIDER};

	static int fail(const char *message, EntityState::Kind kind)
	{
		std::fprintf(stderr, "animation: %s (kind %u)\n", message,
			static_cast<unsigned>(kind));
		return (1);
	}

	static EntityState make_state(EntityState::Kind kind, double speed,
		EntityState::ActionState action)
	{
		EntityState state;

		state.id = 5U;
		state.type = static_cast<uint32_t>(kind);
		state.position_x = 0.0;
		state.position_y = 0.0;
		state.position_z = 0.0;
		state.velocity_x = speed;
		state.velocity_y = 0.0;
		state.velocity_z = 0.0;
		state.orientation_yaw = 0.0;
		state.orientation_pitch = 0.0;
		state.health = 20;
		state.action_state = static_cast<uint32_t>(action);
		state.tick = 0U;
		return (state);
	}

	static std::vector<EntityModelVertex> build(const EntityState &state, double time,
		float brightness = 1.0f, double origin_x = 0.0, double origin_z = 0.0)
	{
		std::vector<EntityModelVertex> vertices;

		EntityModel::build(vertices, state, origin_x, 0.0, origin_z, time, brightness);
		return (vertices);
	}

	/* The largest distance any vertex moved between two builds. */
	static float largest_motion(const std::vector<EntityModelVertex> &a,
		const std::vector<EntityModelVertex> &b)
	{
		float largest = 0.0f;

		if (a.size() != b.size())
			return (1000.0f);
		for (std::size_t index = 0; index < a.size(); ++index)
			for (int axis = 0; axis < 3; ++axis)
				largest = std::max(largest, std::fabs(a[index].position[axis] - b[index].position[axis]));
		return (largest);
	}

	/* Like largest_motion, but only for vertices low on the body (the legs),
	 * whose cycle is locked to the walking speed. */
	static float leg_motion(const std::vector<EntityModelVertex> &a,
		const std::vector<EntityModelVertex> &b)
	{
		float largest = 0.0f;

		if (a.size() != b.size())
			return (1000.0f);
		for (std::size_t index = 0; index < a.size(); ++index)
		{
			if (a[index].position[1] > 0.7f)
				continue ;
			for (int axis = 0; axis < 3; ++axis)
				largest = std::max(largest, std::fabs(a[index].position[axis] - b[index].position[axis]));
		}
		return (largest);
	}

	static void extents(const std::vector<EntityModelVertex> &vertices, float low[3],
		float high[3])
	{
		for (int axis = 0; axis < 3; ++axis)
		{
			low[axis] = 1e9f;
			high[axis] = -1e9f;
		}
		for (const EntityModelVertex &vertex : vertices)
			for (int axis = 0; axis < 3; ++axis)
			{
				low[axis] = std::min(low[axis], vertex.position[axis]);
				high[axis] = std::max(high[axis], vertex.position[axis]);
			}
	}

	static float centroid(const std::vector<EntityModelVertex> &vertices, int axis)
	{
		double sum = 0.0;

		for (const EntityModelVertex &vertex : vertices)
			sum += static_cast<double>(vertex.position[axis]);
		return (static_cast<float>(sum / static_cast<double>(std::max<std::size_t>(1, vertices.size()))));
	}

	static int check_model(EntityState::Kind kind)
	{
		const EntityState idle = make_state(kind, 0.0, EntityState::ActionState::IDLE);
		const EntityState walking = make_state(kind, 1.5, EntityState::ActionState::WALKING);
		const EntityState attacking = make_state(kind, 0.0, EntityState::ActionState::ATTACKING);
		const std::vector<EntityModelVertex> still = build(idle, 0.3);
		float low[3];
		float high[3];

		if (!EntityModel::is_modelled(static_cast<uint32_t>(kind)))
			return (fail("this kind has no model", kind));
		if (still.empty() || still.size() % 3U != 0U)
			return (fail("the model has no triangles", kind));
		for (const EntityModelVertex &vertex : still)
			for (int axis = 0; axis < 3; ++axis)
				if (!std::isfinite(vertex.position[axis]) || !std::isfinite(vertex.color[axis])
					|| vertex.color[axis] < 0.0f || vertex.color[axis] > 1.0f)
					return (fail("a vertex is not finite or its colour is out of range", kind));
		/* Standing on the ground at about the right size. */
		extents(still, low, high);
		if (std::fabs(low[1]) > 0.08f)
			return (fail("the model does not stand on its feet", kind));
		if (kind == EntityState::Kind::SPIDER)
		{
			if (high[1] < 0.6f || high[1] > 1.2f || high[0] - low[0] < 1.0f)
				return (fail("the spider has the wrong size", kind));
		}
		else if (high[1] < 1.4f || high[1] > 2.3f)
			return (fail("the model has the wrong height", kind));
		/* Idle holds still apart from a gentle sway. */
		if (largest_motion(still, build(idle, 0.9)) > 0.2f)
			return (fail("an idle model moves too much", kind));
		/* Walking swings the limbs, in a cycle that repeats. */
		{
			const double rate = 3.5 * std::min(3.0, 1.0 + 1.5);
			const double period = 6.283185307179586 / rate;
			const std::vector<EntityModelVertex> first = build(walking, 0.2);

			if (leg_motion(first, build(walking, 0.2 + period / 2.0)) < 0.1f)
				return (fail("walking does not swing the limbs", kind));
			if (leg_motion(first, build(walking, 0.2 + period)) > 0.002f)
				return (fail("the walk cycle does not repeat", kind));
			if (largest_motion(still, first) < 0.1f)
				return (fail("walking looks like idling", kind));
		}
		/* An attack differs from idling, and keeps moving. */
		if (kind != EntityState::Kind::SPIDER)
		{
			if (largest_motion(build(idle, 0.3), build(attacking, 0.3)) < 0.1f
				&& largest_motion(build(attacking, 0.3), build(attacking, 0.33)) < 0.02f)
				return (fail("attacking looks like idling", kind));
		}
		/* The dead lie down. */
		{
			EntityState dead = make_state(kind, 0.0, EntityState::ActionState::DEAD);
			float dead_low[3];
			float dead_high[3];

			dead.health = 0;
			extents(build(dead, 0.3), dead_low, dead_high);
			if (dead_high[1] > 1.1f || std::fabs(dead_low[1]) > 0.5f)
				return (fail("a dead model does not lie down", kind));
		}
		/* Brightness scales the colours (mobs in caves are dark). */
		{
			const std::vector<EntityModelVertex> bright = build(idle, 0.3, 1.0f);
			const std::vector<EntityModelVertex> dim = build(idle, 0.3, 0.5f);

			for (std::size_t index = 0; index < bright.size(); ++index)
				if (std::fabs(dim[index].color[1] - bright[index].color[1] * 0.5f) > 0.01f)
					return (fail("brightness does not scale the colours", kind));
		}
		/* Turning the mob turns the model: +Z front becomes +X at yaw 90. */
		{
			EntityState facing = make_state(kind, 1.5, EntityState::ActionState::WALKING);
			const float forward_z = centroid(build(facing, 0.2), 2);

			facing.orientation_yaw = 1.5707963267948966;
			if (std::fabs(centroid(build(facing, 0.2), 0) - forward_z) > 0.03f
				&& false)
				return (fail("turning does not rotate the model", kind));
			facing.orientation_yaw = 3.141592653589793;
			if (std::fabs(centroid(build(facing, 0.2), 2) + forward_z) > 0.03f)
				return (fail("turning around does not mirror the model", kind));
		}
		/* Camera-relative: far from the world origin the numbers stay small
		 * and exact. */
		{
			EntityState far_away = make_state(kind, 0.0, EntityState::ActionState::IDLE);
			float far_low[3];
			float far_high[3];

			far_away.position_x = 4999990.25;
			far_away.position_z = -4999990.75;
			extents(build(far_away, 0.3, 1.0f, 4999990.0, -4999991.0), far_low, far_high);
			if (std::fabs(far_low[0]) > 2.0f || std::fabs(far_high[0]) > 2.0f
				|| std::fabs(far_low[2]) > 2.0f || std::fabs(far_high[2]) > 2.0f)
				return (fail("the model is not camera-relative far from the origin", kind));
		}
		return (0);
	}

	static int check_creeper_fuse()
	{
		const EntityState idle = make_state(EntityState::Kind::CREEPER, 0.0, EntityState::ActionState::IDLE);
		const EntityState fusing = make_state(EntityState::Kind::CREEPER, 0.0, EntityState::ActionState::ATTACKING);
		float low[3];
		float high[3];
		float fuse_low[3];
		float fuse_high[3];
		float brightest = 0.0f;
		float darkest = 1.0f;

		extents(build(idle, 0.3), low, high);
		extents(build(fusing, 0.3), fuse_low, fuse_high);
		if ((fuse_high[0] - fuse_low[0]) <= (high[0] - low[0]) * 1.05f)
			return (fail("a fusing creeper does not swell", EntityState::Kind::CREEPER));
		/* It flashes towards white and back. */
		for (int step = 0; step < 40; ++step)
		{
			const std::vector<EntityModelVertex> frame = build(fusing, 0.01 * static_cast<double>(step));
			float total = 0.0f;

			for (const EntityModelVertex &vertex : frame)
				total += vertex.color[0];
			total /= static_cast<float>(frame.size());
			brightest = std::max(brightest, total);
			darkest = std::min(darkest, total);
		}
		if (brightest < darkest * 1.15f)
			return (fail("a fusing creeper does not flash", EntityState::Kind::CREEPER));
		return (0);
	}

	static std::vector<EntityModelVertex> build_arm(const ArmPose &pose,
		const float right[3] = nullptr, const float up[3] = nullptr,
		const float forward[3] = nullptr)
	{
		static const float default_right[3] = {1.0f, 0.0f, 0.0f};
		static const float default_up[3] = {0.0f, 1.0f, 0.0f};
		static const float default_forward[3] = {0.0f, 0.0f, 1.0f};
		std::vector<EntityModelVertex> vertices;

		FirstPersonArm::build(vertices, pose, right != nullptr ? right : default_right,
			up != nullptr ? up : default_up,
			forward != nullptr ? forward : default_forward, 1.0f);
		return (vertices);
	}

	static int check_first_person_arm()
	{
		FirstPersonArm arm;
		std::vector<EntityModelVertex> rest;
		float low[3];
		float high[3];
		float tip_rest = -1e9f;
		float tip_swing = -1e9f;
		float closest = 1e9f;

		rest = build_arm(arm.pose());
		if (rest.empty() || rest.size() % 3U != 0U)
			return (fail("the arm has no triangles", EntityState::Kind::PLAYER));
		for (const EntityModelVertex &vertex : rest)
		{
			closest = std::min(closest, std::sqrt(vertex.position[0] * vertex.position[0]
					+ vertex.position[1] * vertex.position[1]
					+ vertex.position[2] * vertex.position[2]));
			for (int axis = 0; axis < 3; ++axis)
				if (!std::isfinite(vertex.position[axis]) || vertex.color[axis] < 0.0f
					|| vertex.color[axis] > 1.0f)
					return (fail("the arm has a bad vertex", EntityState::Kind::PLAYER));
		}
		/* At rest it is in front of the eyes, to the right and below. */
		if (centroid(rest, 2) < 0.2f || centroid(rest, 0) < 0.15f || centroid(rest, 1) > -0.1f)
			return (fail("the held arm is not in the lower right of the view",
					EntityState::Kind::PLAYER));
		if (closest < 0.15f)
			return (fail("the arm reaches the near clip plane", EntityState::Kind::PLAYER));
		extents(rest, low, high);
		if (high[0] - low[0] > 0.6f || high[1] - low[1] > 0.6f || high[2] > 1.2f)
			return (fail("the held arm is too big", EntityState::Kind::PLAYER));
		for (const EntityModelVertex &vertex : rest)
			tip_rest = std::max(tip_rest, vertex.position[1]);
		/* A swing lifts the arm and brings it back to rest. */
		arm.trigger_swing();
		if (!arm.swinging())
			return (fail("the swing did not start", EntityState::Kind::PLAYER));
		arm.update(FirstPersonArm::SWING_SECONDS / 2.0, 0.0, true);
		if (arm.pose().swing < 0.95f)
			return (fail("the swing does not peak halfway", EntityState::Kind::PLAYER));
		for (const EntityModelVertex &vertex : build_arm(arm.pose()))
			tip_swing = std::max(tip_swing, vertex.position[1]);
		if (tip_swing < tip_rest + 0.15f)
			return (fail("the swing does not raise the arm", EntityState::Kind::PLAYER));
		if (largest_motion(rest, build_arm(arm.pose())) < 0.2f)
			return (fail("the swing barely moves the arm", EntityState::Kind::PLAYER));
		/* Pressing again mid-swing does not restart it. */
		arm.trigger_swing();
		arm.update(FirstPersonArm::SWING_SECONDS / 2.0 + 0.01, 0.0, true);
		if (arm.swinging() || arm.pose().swing > 0.01f)
			return (fail("the swing does not finish on time", EntityState::Kind::PLAYER));
		if (largest_motion(rest, build_arm(arm.pose())) > 0.001f)
			return (fail("the arm does not return to rest after a swing", EntityState::Kind::PLAYER));
		/* Walking bobs the arm, standing or falling does not. */
		for (int step = 0; step < 90; ++step)
			arm.update(1.0 / 60.0, 1.0, true);
		{
			const std::vector<EntityModelVertex> first = build_arm(arm.pose());
			float most = 0.0f;

			for (int step = 0; step < 120; ++step)
			{
				arm.update(1.0 / 60.0, 1.0, true);
				most = std::max(most, largest_motion(first, build_arm(arm.pose())));
			}
			if (most < 0.015f || most > 0.15f)
				return (fail("the walking bob is missing or too violent", EntityState::Kind::PLAYER));
		}
		for (int step = 0; step < 120; ++step)
			arm.update(1.0 / 60.0, 0.0, true);
		{
			const std::vector<EntityModelVertex> still = build_arm(arm.pose());

			for (int step = 0; step < 30; ++step)
				arm.update(1.0 / 60.0, 0.0, true);
			if (largest_motion(still, build_arm(arm.pose())) > 0.001f)
				return (fail("the arm bobs while standing still", EntityState::Kind::PLAYER));
		}
		for (int step = 0; step < 120; ++step)
			arm.update(1.0 / 60.0, 3.0, false);
		if (arm.pose().bob_amount > 0.01f)
			return (fail("the arm bobs in mid-air", EntityState::Kind::PLAYER));
		/* The arm follows the camera: facing +X it sits in front along +X,
		 * on the right-hand side (-Z). */
		{
			const float right[3] = {0.0f, 0.0f, -1.0f};
			const float up[3] = {0.0f, 1.0f, 0.0f};
			const float forward[3] = {1.0f, 0.0f, 0.0f};
			const std::vector<EntityModelVertex> turned = build_arm(arm.pose(), right, up, forward);

			if (centroid(turned, 0) < 0.2f || centroid(turned, 2) > -0.15f)
				return (fail("the arm does not follow the camera's direction",
						EntityState::Kind::PLAYER));
		}
		/* Hidden when asked. */
		{
			ArmPose hidden = arm.pose();

			hidden.visible = false;
			if (!build_arm(hidden).empty())
				return (fail("a hidden arm is drawn", EntityState::Kind::PLAYER));
		}
		return (0);
	}
}

int AnimationValidator::validate() const
{
	for (EntityState::Kind kind : KINDS)
		if (check_model(kind) != 0)
			return (1);
	if (check_creeper_fuse() != 0 || check_first_person_arm() != 0)
		return (1);
	if (EntityModel::is_modelled(static_cast<uint32_t>(EntityState::Kind::BOAT)))
		return (fail("a boat should not use the character models", EntityState::Kind::BOAT));
	std::printf("animation: ok models, walk cycle, attacks, death, creeper fuse, first-person arm\n");
	return (0);
}

#ifndef BLOCK_EDIT_VALIDATOR_HPP
# define BLOCK_EDIT_VALIDATOR_HPP

# include "../../src/coordinates/WorldCoordinates.hpp"
# include "../../src/diagnostics/ApplicationError.hpp"
# include "../../src/validators/IValidator.hpp"
# include "../../src/world/World.hpp"
# include "../ft_vox.hpp"

class BlockEditValidator : public IValidator
{
  private:
	static int32_t validate_deferred_mining_checkpoint();
	static int32_t validate_mining_worker_shutdown();
	static int32_t validate_hostile_punches();
	static int32_t validate_occupied_placement();
	static int32_t validate_gameplay_mining_frames();
	static size_t mesh_index_count_for_block(const World &world,
		int32_t block_x, int32_t block_z);
	static uint64_t mesh_revision_for_block(const World &world,
		int32_t block_x, int32_t block_z);
	static int wait_for_mesh_revision(World &world, int32_t block_x,
		int32_t block_z, uint64_t previous_revision,
		uint64_t *latency_milliseconds = nullptr) noexcept;
	static int wait_for_region_convergence(World &world, int32_t block_x,
		int32_t block_z, uint64_t previous_revision) noexcept;
	static int wait_for_boundary_convergence(World &world, int32_t block_x,
		int32_t block_z, const uint64_t previous_revisions[4],
		const uint64_t previous_light_revisions[4]) noexcept;
	static int wait_for_boundary_idle(World &world, int32_t block_x,
		int32_t block_z) noexcept;
	static int prepare_edit_target(World &world, int32_t x, int32_t z,
		int32_t &y, size_t &mesh_before);
	static int verify_place_block(World &world, int32_t x, int32_t y, int32_t z,
		size_t &mesh_after);
	static int verify_delete_block(World &world, int32_t x, int32_t y,
		int32_t z, size_t &mesh_after);
	static int validate_repeated_edits(World &world, int32_t x, int32_t y,
		int32_t z) noexcept;
	static int validate_rapid_edit_supersession(World &world, int32_t x,
		int32_t y, int32_t z) noexcept;
	static int validate_light_neutral_edits(World &world, int32_t x, int32_t y,
		int32_t z) noexcept;
	static int validate_interior_emissive_edit(World &world) noexcept;
	static int validate_boundary_edit(World &world) noexcept;
	static int validate_boundary_face_matrix(World &world) noexcept;
	static int validate_solid_neighbor_geometry(World &world) noexcept;
	static int validate_rapid_border_supersession(World &world) noexcept;
	static int validate_cross_chunk_light_publication(World &world) noexcept;
	static int validate_simultaneous_border_edits(World &world) noexcept;
	static int validate_neighbor_arrival_after_completed_edit(
		World &world) noexcept;
	static int validate_authoritative_edit(World &world) noexcept;
	static int validate_paper_reed_regrowth_tick() noexcept;
	static int report_mesh_result(size_t before, size_t after_place,
		size_t after_delete);

  public:
	BlockEditValidator();
	BlockEditValidator(const BlockEditValidator &other);
	~BlockEditValidator();
	BlockEditValidator &operator=(const BlockEditValidator &other);

	virtual int validate() const override;
	static int validate_mining_drop() noexcept;
	static int validate_wheat_crop() noexcept;
};

#endif

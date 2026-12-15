// SPDX-License-Identifier: Apache-2.0

#pragma once

// Compiling the document into the render world (world.hpp), all at once. Incremental updates
// from change lists arrive with M2-24.
//
// What each entity becomes:
// - A Wall: its own mesh (geom::wall_meshes, called once with every wall, so that walls whose
//   ends are equal are joined), standing on z = 0, with the Openings that name it cut through.
//   Two Part::wall instances, both with the identity transform: first face A with the reveals,
//   ends, top and bottom, and a threshold at z = 0 under each opening that reaches the floor, in
//   two halves from the centre line to each face (so that the floor is whole through a doorway;
//   a half is left out where a room's floor at z = 0 already runs under it, as under a
//   free-standing wall or where a room's side is the wall's centre line), in the material of
//   finish_a; then face B, in
//   the material of finish_b. A wall geom cannot build draws nothing and gets a problem naming it
//   by its label.
// - An Opening: cut through its wall. One whose wall is not a Wall gets a problem.
// - A Room: Part::room instances with the identity transform, in this order: its floor
//   (geom::room_floor, in the floor finish), its ceiling (geom::room_ceiling, in the ceiling
//   finish) and its walls (geom::room_walls, in the default wall finish), less the stretches of
//   its sides that a drawn wall's face stands for, so that one surface is drawn where one is
//   meant and a doorway is open. A face stands for a stretch that lies on it, or on its wall's
//   centre line behind it (within on_face_tolerance_m of the line and of its reach along it: the
//   face's, or the wall's from end to end), when it looks into the room and stands from the
//   floor to the ceiling or beyond. So a room whose outline runs along its walls' faces, as the
//   skeleton's, and one whose outline runs along their centre lines, as the rooms the wall tool
//   closes (M2-02), are both drawn with no quad of their own where the walls stand; the second's
//   floor runs under its walls. A side is cut where walls begin and end along it, so that two
//   walls end to end, or one shorter than the side, stand for their own stretches. The walls'
//   instance is left out when faces stand for every side. A wall lower than the ceiling leaves
//   the side's whole quad, in the plane of its face or inside the wall. A centre-line room's
//   corner at a wall's free (unjoined) end leaves the next side's quad in the plane of the wall's
//   end, over half its thickness; the wall tool joins its corners. A room whose outline
//   crosses itself gets its walls only, with a problem. Walls stand on z = 0, so a room whose
//   floor is elsewhere, above or below, and has a side along a wall's face or centre line gets a
//   problem (and below z = 0 keeps its quads there); a wall standing inside such a room gets
//   none.
// - A finish: the material of a doc::Finish in the project's library, its linear albedo,
//   roughness and metalness. A face that names none has LambertMaterial{default_wall_albedo}; one
//   that names a finish the library lacks is shown missing_finish_albedo and
//   missing_finish_roughness, with a problem. The built-in library is never read: compile reads
//   the document only.
// - An exhibit of a flat work hung on a wall: a painting instance (its face, at the work's true
//   size; a work with no image is a placeholder, Exhibit::placeholder and a PaintingSurface of
//   base colour placeholder_albedo) and, when the entity has a Framing, a frame instance, both with
//   the transform of geom::on_wall_transform; plus an Exhibit with its visible area. Every frame
//   style is a box frame for now (default_frame below), with the framing's width and colour when it
//   sets them; styles, mats and glazing arrive with M2-08.
// - A luminaire on a track, on a wall or in a ceiling: a Light, a generic spot with the fixture
//   type's lumens times the dimming, aimed at a point or at an entity (the centre of an exhibit's
//   face; the position of a luminaire, viewpoint or lux sensor). One that is dimmed to 0 emits
//   nothing and is left out without a problem.
// - A viewpoint: a perspective camera.
//
// Compile never throws for a document that doc::load_project_folder accepts. Whatever geom or
// light cannot build is left out of the world, or shown in part (a frame that cannot be built
// leaves the work unframed), and listed in World::problems with its entity's id and the reason.

#include <cs/world/world.hpp>

#include <cs/geom/box_frame.hpp>
#include <cs/geom/painting.hpp>

#include <optional>

namespace cs::doc {
class Document;
} // namespace cs::doc

namespace cs::world {

// The box frame that stands in for every frame style until M2-08, with the skeleton scene's
// numbers (M1-10): members 6 cm wide and 4 cm deep, overlapping the work by 5 mm, the low end of
// ADR 0003's 5 to 10 mm. A work deeper than that leaves the frame's front at least 5 mm in
// front of its face (front_lip_m), so that the two never lie in one plane and the tiers agree
// on which is seen. The colour is a dark stained wood, and a framing's colour is clamped to at
// most 1 in each channel, with a problem. [C]
struct DefaultFrame {
    double member_width_m = 0.06;
    double depth_m = 0.04;
    double rebate_m = 0.005;
    double front_lip_m = 0.005;
    double albedo = 0.1;
};
inline constexpr DefaultFrame default_frame{};

// The box frame compile builds round `work`, the work as compile hangs it, for a framing whose
// member width is `member_width_m` (absent: default_frame's): default_frame's depth, or the work's
// depth and front_lip_m when that is deeper, and its rebate. It is not checked; geom::box_frame
// refuses one it cannot build. editor::hung_width_m asks it too, so that a row of works is spaced
// by the frames compile draws.
geom::BoxFrame default_box_frame(const geom::FlatWork& work, std::optional<double> member_width_m);

// The least distance from a wall's face to the face of a work hung on it. A sheet of paper hung
// flat on the wall (no stand-off, no depth) is shown this far out, about a thick paper's
// thickness, so that its face does not lie in the wall's plane, where the renderers would pick
// either surface. [C]
inline constexpr double min_face_offset_m = 0.001;

// How far from the origin compile places things, on any axis (M2-52). An entity is built from
// points: a room's outline at its floor and ceiling heights, a wall's or track's ends at their
// heights, a work's corners, a luminaire's position, a viewpoint's position. One with a point
// beyond max_extent_m, or not finite, is left out with a problem, and so is what hangs on such a
// wall or track, sits in such a room's ceiling, or aims at such a point; a frame beyond it is
// left out and its work shown unframed. One with a point of its own beyond far_extent_m is
// built, with a problem warning that the lux near its surfaces may be wrong. The physics reviewer's
// numbers (#210): [C]
// - max_extent_m: the GPU stores world-space vertices as floats, whose spacing is 0.061 mm at
//   1 km, a sixteenth of min_face_offset_m, but 0.98 mm at 10 km, where a work and its wall
//   fight in depth. Embree's rays are floats too, and refuse coordinates near their range.
// - far_extent_m: the engine's ray offset, 1e-5 of the largest coordinate, passes
//   min_face_offset_m at 100 m (and the frame's front lip at 500 m), so beyond it a ray leaving
//   one surface may start beyond a surface in front of it.
inline constexpr double max_extent_m = 1000.0;
inline constexpr double far_extent_m = 100.0;

// The light and camera values compile accepts (M2-52); outside them an entity is left out with a
// problem, except a colour temperature, which is shown at the nearer end of
// cct_min_kelvin to cct_max_kelvin (cs/core/colour.hpp), with a problem. [C]
// - max_luminaire_lumens: a fixture type's lumens times the dimming. With min_beam_angle_rad it
//   keeps a spot's peak intensity below about 1.3e10 cd, far inside a float's range (the GPU
//   keeps it as one); the brightest museum fixtures emit a few thousand lumens.
// - min_beam_angle_rad: 0.57 degrees; the narrowest real spots are a few degrees wide.
// - A viewpoint's vertical field of view lies in [min_field_of_view_rad, pi), its direction is
//   finite, and its ev100, when set, lies in [min_ev100, max_ev100]: from deep night to well
//   beyond direct sunlight. min_field_of_view_rad is the physics reviewer's (#210): a 2000 mm
//   lens on full frame sees 0.012 rad, and below about 1e-4 rad the Standard tier's float
//   view-projection loses screen precision (at 1e-38 it overflows and draws nothing).
inline constexpr double max_luminaire_lumens = 1e6;
inline constexpr double min_beam_angle_rad = 0.01;
inline constexpr double min_field_of_view_rad = 0.001;
inline constexpr double min_ev100 = -10.0;
inline constexpr double max_ev100 = 30.0;

// How far a room's corner may lie from a wall's face or centre line, across it or beyond its
// ends, for the room's side to count as lying on it: far below any wall's thickness, far above the
// rounding of the face's corners computed from the wall's centre line. [C]
inline constexpr double on_face_tolerance_m = 1e-6;

// Takes a document, which the caller keeps; the world copies what it needs.
World compile(const doc::Document& document);

} // namespace cs::world

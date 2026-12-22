// SPDX-License-Identifier: Apache-2.0

#pragma once

// The wall tool (ADR 0006, Building): walls drawn on the floor plan point to point, as a curator
// draws them from a plan, with lengths typed in the measurements box, snapping to the ends of
// walls, to right angles and to a 1 cm grid. Each wall is one transaction, so one undo step;
// closing a loop also makes the room the walls enclose.
//
// The clicked points are the ends of the walls' centre lines (doc::Wall::start_m and end_m). The
// walls of a chain join where they meet, because each wall starts at a copy of the end of the one
// before it, and an end snapped to an existing wall's end is a copy of that end:
// geom::wall_meshes joins only ends that are exactly equal.

#include <cs/editor/commands/room.hpp>
#include <cs/editor/tool.hpp>

#include <cs/doc/components.hpp>
#include <cs/doc/document.hpp>
#include <cs/doc/uuid.hpp>

#include <glm/vec2.hpp>

#include <numbers>
#include <optional>
#include <string_view>
#include <vector>

namespace cs::editor {

// A point within this distance of an existing wall's end snaps to that end (ADR 0006). [C]
inline constexpr double wall_endpoint_snap_m = 0.15;

// A direction within this angle of a multiple of 90 degrees from the previous wall snaps to it.
// [C]
inline constexpr double wall_direction_snap_rad = 5.0 * std::numbers::pi / 180.0;

// Points that snap to nothing else snap to a grid of this pitch, and a length along a snapped
// direction to a multiple of it (ADR 0006). [C]
inline constexpr double wall_grid_m = 0.01;

// The end of a typed length within this distance of an existing wall's end is that end, so that
// typed lengths close a loop exactly although their sum is rounded: a tenth of a millimetre, far
// below anything a curator types, far above rounding. [C]
inline constexpr double wall_typed_join_m = 1e-4;

// The walls the tool draws. ADR 0006's 3.5 m galleries, as the skeleton scene's.
struct WallToolSettings {
    double height_m = 3.5;                         // > 0, finite; also the room's ceiling
    double thickness_m = default_wall_thickness_m; // > 0, finite
};

// Draws walls.
//
// Pointer: a pointer event stands for the point where its ray meets the floor, z = 0, coming from
// above (ray_origin_m.z >= 0 and ray_direction.z < 0). A pointer event whose ray does not meet the
// floor there, or meets it at a point that is not finite, is not handled.
//
// Snapping: the point under the pointer is snapped, unless the event's snap_off modifier is held,
// in this order:
//   1. Endpoint: the nearest end of a wall of the document within wall_endpoint_snap_m (at that
//      distance or less), the end's value copied exactly; the start of the wall being drawn is not
//      a candidate. Guide GuideKind::endpoint, from the point under the pointer to the end.
//   2. Direction, only while a wall is being drawn: when the direction from its start to the
//      point is within wall_direction_snap_rad of a multiple of 90 degrees from the reference
//      direction, the point moves onto that direction, its distance from the start along it rounded
//      to a multiple of wall_grid_m. The reference is the direction of the previous wall of the
//      chain, or, for the first wall of a chain, the x axis. Guide GuideKind::direction, from the
//      start to the snapped point.
//   3. Grid: otherwise x and y are each rounded to the nearest multiple of wall_grid_m.
// With snap_off, the point is used as it is, and there is no snap guide.
//
// Drawing:
//   - A primary press (or Enter, at the last snapped pointer position) with no wall being drawn
//     starts a chain: the snapped point is the first wall's start. It is handled and finishes
//     nothing.
//   - While a wall is being drawn, a primary press ends it at the snapped point, and so does
//     Enter once the pointer has moved since the wall being drawn started (before that, Enter is
//     refused with a warning: the last pointer position was aimed from an earlier start); a
//     TypedEvent with TypedField::length and a value > 0 ends it that far from the start along
//     the current direction: from the start to the last snapped pointer position when the pointer
//     has moved since the wall being drawn started (and is not at the start), or else the
//     reference direction: lengths typed one after another without moving the pointer go on
//     along the previous wall, never back from a pointer position aimed from an earlier start. A
//     typed end within wall_typed_join_m of an existing wall's end is that end, copied. The
//     response holds a transaction named "Draw wall" that adds one entity: a doc::Wall from the
//     start to the end, settings' height and thickness, labelled with the first of
//     unused_wall_labels and named "Wall <label>". The next wall of the chain starts at its end.
//   - Closing a loop: when the end is exactly the chain's first start and the chain has at least
//     two walls before this one, the same transaction, named "Draw wall and room", also adds an
//     entity named "Room" with a doc::Room whose outline is the starts of the chain's walls, in
//     order, turned anticlockwise if they run clockwise; its floor is at 0 and its ceiling at the
//     settings' height. The chain ends. If the walls cross, so that the outline is not simple, the
//     wall is added without a room and the warning says so. If the document already has a room
//     on the floor at 0 through the same corners (walls drawn around a room that had none), the
//     wall is added without a second room, as "Draw wall".
//     A loop drawn clockwise (and not crossing itself) has every wall of the chain turned in the
//     same transaction, the closing one included: start_m and end_m swap, so that face A, on the
//     left of the line from start to end (ADR 0008), looks into the room, as the skeleton's walls
//     do and as Add painting expects. Labels, names and the exact values of the ends stay, so the
//     joints stay; undoing the step gives the walls back as drawn. If something already hangs on a
//     wall of the chain or is cut into it (an opening, or a placement on it or hosted by it), which
//     turning would move to the other face, no wall is turned and the warning says so.
//   - Refusals, handled with a warning and no transaction, the wall still being drawn: an end
//     equal to the start; a typed length that is not > 0; and a wall that geom::wall_meshes, given
//     the document's walls and the new one, refuses, such as one meeting another at under about
//     2.3 degrees. The warning is then geom's problem sentence for the new wall.
//   - A TypedEvent with no wall being drawn, or for the u or h field, is not handled.
//   - Escape ends the chain; the walls drawn stay. Handled only when a chain was in progress.
//   - Backspace takes back the last step of the chain: with walls drawn in it, a transaction named
//     "Take back wall" that removes the last one (if the document still has it), and the wall
//     being drawn starts where that one started; with only a start, the start is dropped and the
//     chain ends. Not handled when no chain is in progress.
//   - Pointer moves update the preview and guides, and are the last pointer position Enter and
//     typed lengths use, even when they are not handled; handled only while a chain is in progress.
//     Releases, and the secondary and middle buttons, are not handled.
//
// Preview: while a wall is being drawn and the snapped point differs from its start, the wall as
// it would be added, under the id it will be added with, labelled and named as it would be.
//
// Guides: the snap guide of the last pointer position, if any, then, while a wall is being drawn,
// GuideKind::length from the start to the snapped point, labelled with format_length in the
// document's display units. Guides lie on the floor, z = 0. cancel() clears the chain, the last
// pointer position, the preview and the guides.
class WallTool final : public Tool {
  public:
    // Throws std::invalid_argument unless the settings' height and thickness are finite and > 0.
    explicit WallTool(doc::IdGenerator& ids, WallToolSettings settings = {});

    std::string_view name() const override { return "Wall"; }
    ToolResponse handle(const InputEvent& event, const doc::Document& document) override;
    Preview preview() const override;
    std::vector<Guide> guides() const override;
    void cancel() override;

  private:
    // A point, snapped; an existing wall's end it snapped to is copied into it exactly.
    struct Snapped {
        glm::dvec2 point{0.0};
        std::optional<glm::dvec2> direction; // the direction snapped to, of unit length
        std::optional<Guide> guide;
        doc::Vec2 value() const { return {point.x, point.y}; }
    };
    // The last pointer position on the floor, before snapping.
    struct Pointer {
        glm::dvec2 point_m{0.0};
        bool snap_off = false;
    };

    ToolResponse on_pointer(const PointerEvent& pointer, const doc::Document& document);
    ToolResponse on_key(Key key, const doc::Document& document);
    ToolResponse on_typed(const TypedValue& typed, const doc::Document& document);
    // Starts a chain, or ends the wall being drawn, at `end`.
    ToolResponse click(const doc::Vec2& end, const doc::Document& document);
    Snapped snap(glm::dvec2 point, bool snap_off, const doc::Document& document) const;
    glm::dvec2 reference_direction() const;
    // The wall from start to end, lettered and named as the next wall of the document.
    doc::Entity new_wall(const doc::Document& document, const doc::Vec2& start,
                         const doc::Vec2& end) const;
    // Remakes the preview and guides for the pointer and the chain as they are now; the second
    // form with the pointer already snapped.
    void update_view(const doc::Document& document);
    void update_view(const doc::Document& document, const Snapped& snapped);
    void end_chain();

    doc::IdGenerator* ids_;
    WallToolSettings settings_;

    // The chain in progress: the starts of the walls drawn in it, then the start of the wall being
    // drawn; empty when there is none. walls_ holds the ids of the walls drawn, one fewer.
    std::vector<doc::Vec2> starts_;
    std::vector<doc::Uuid> walls_;
    std::optional<doc::Uuid> next_id_; // the id the next wall drawn will have

    std::optional<Pointer> pointer_;
    bool aimed_ = false; // whether the pointer has moved since the wall being drawn started
    Preview preview_;
    std::vector<Guide> guides_;
};

} // namespace cs::editor

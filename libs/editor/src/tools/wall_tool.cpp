// SPDX-License-Identifier: Apache-2.0

#include <cs/editor/tools/wall_tool.hpp>

#include "commands/common.hpp"

#include <cs/doc/transaction.hpp>
#include <cs/geom/room.hpp>
#include <cs/geom/walls.hpp>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>

namespace cs::editor {

namespace {

ToolResponse handled(std::string warning = {}) {
    ToolResponse response;
    response.handled = true;
    response.warning = std::move(warning);
    return response;
}

bool is_finite(glm::dvec2 v) {
    return std::isfinite(v.x) && std::isfinite(v.y);
}

// Where the pointer's ray, coming from above, meets the floor (z = 0).
std::optional<glm::dvec2> floor_point(const PointerEvent& pointer) {
    const glm::dvec3 origin = pointer.ray_origin_m;
    const glm::dvec3 direction = pointer.ray_direction;
    if (!(origin.z >= 0.0) || !(direction.z < 0.0)) {
        return std::nullopt;
    }
    const double t = -origin.z / direction.z;
    const glm::dvec2 point{origin.x + direction.x * t, origin.y + direction.y * t};
    return is_finite(point) ? std::optional(point) : std::nullopt;
}

glm::dvec3 on_floor(glm::dvec2 point) {
    return {point.x, point.y, 0.0};
}

// The direction from `from` to `to`, of unit length: divided by its length rather than
// normalised, so that a direction along an axis is the axis exactly. nullopt when the points are
// equal, or so far apart that the length overflows.
std::optional<glm::dvec2> unit_direction(glm::dvec2 from, glm::dvec2 to) {
    const glm::dvec2 direction = (to - from) / glm::length(to - from);
    if (!is_finite(direction) || direction == glm::dvec2(0.0)) {
        return std::nullopt;
    }
    return direction;
}

double round_to_grid(double value_m) {
    const double steps_per_m = std::round(1.0 / wall_grid_m);
    return std::round(value_m * steps_per_m) / steps_per_m;
}

// The end of a wall of the document nearest `point`, within `within_m`, other than `except`; of
// ends equally near, the first in the document's order. nullopt when there is none.
std::optional<doc::Vec2> nearest_end(const doc::Document& document, glm::dvec2 point,
                                     double within_m, const std::optional<doc::Vec2>& except) {
    std::optional<doc::Vec2> nearest;
    double nearest_m = within_m;
    for (const auto& [id, entity] : document.entities()) {
        if (!entity.wall) {
            continue;
        }
        for (const doc::Vec2& end : {entity.wall->start_m, entity.wall->end_m}) {
            if (end == except) {
                continue;
            }
            const double distance_m = glm::distance(point, detail::to_glm(end));
            if (nearest ? distance_m < nearest_m : distance_m <= nearest_m) {
                nearest = end;
                nearest_m = distance_m;
            }
        }
    }
    return nearest;
}

geom::Wall to_geom(const doc::Wall& wall) {
    return {.start_m = detail::to_glm(wall.start_m),
            .end_m = detail::to_glm(wall.end_m),
            .height_m = wall.height_m,
            .thickness_m = wall.thickness_m,
            .openings = {}};
}

bool shares_an_end(const doc::Wall& a, const doc::Wall& b) {
    return a.start_m == b.start_m || a.start_m == b.end_m || a.end_m == b.start_m ||
           a.end_m == b.end_m;
}

// Why geom cannot build `wall` among the document's walls, or a wall it would join; empty when it
// can. Only the walls sharing an end with it change, so only they and the walls they join, which
// shape their other ends, are given; a problem one of them has already is not the new wall's
// doing. Openings do not shape joints.
std::string wall_problem(const doc::Document& document, const doc::Wall& wall) {
    std::vector<const doc::Wall*> joined; // sharing an end with `wall`
    for (const auto& [id, entity] : document.entities()) {
        if (entity.wall && shares_an_end(*entity.wall, wall)) {
            joined.push_back(&*entity.wall);
        }
    }
    std::vector<geom::Wall> walls;
    std::ranges::transform(joined, std::back_inserter(walls),
                           [](const doc::Wall* other) { return to_geom(*other); });
    for (const auto& [id, entity] : document.entities()) {
        if (entity.wall && std::ranges::find(joined, &*entity.wall) == joined.end() &&
            std::ranges::any_of(joined, [&](const doc::Wall* other) {
                return shares_an_end(*entity.wall, *other);
            })) {
            walls.push_back(to_geom(*entity.wall));
        }
    }
    const std::vector<geom::BuiltWall> before = geom::wall_meshes(walls);
    walls.push_back(to_geom(wall));
    const std::vector<geom::BuiltWall> after = geom::wall_meshes(walls);
    if (!after.back().problem.empty()) {
        return after.back().problem;
    }
    for (std::size_t i = 0; i < joined.size(); ++i) {
        if (before[i].problem.empty() && !after[i].problem.empty()) {
            const std::string name =
                joined[i]->label.empty() ? "A wall it joins" : "Wall " + joined[i]->label;
            return name + " could not be built with this wall: " + after[i].problem;
        }
    }
    return {};
}

// The room a closed chain of walls encloses, its outline anticlockwise, and whether the chain ran
// clockwise.
struct Enclosure {
    doc::Room room;
    bool clockwise = false;
};

// The room the closed chain of walls through `corners` encloses, or why it encloses none.
std::variant<Enclosure, std::string> enclosed_room(std::vector<doc::Vec2> corners,
                                                   double height_m) {
    if (corners.size() > geom::max_outline_points) {
        return "A room has at most " + std::to_string(geom::max_outline_points) +
               " corners, so these walls enclose no room.";
    }
    std::vector<glm::dvec2> outline(corners.size());
    std::ranges::transform(corners, outline.begin(), detail::to_glm);
    try {
        geom::triangulate_outline(outline);
    } catch (const std::invalid_argument&) {
        return std::string("These walls cross or touch one another, so they enclose no room.");
    }
    // The shoelace formula, positive when anticlockwise, from the first corner as geom measures
    // it, so that the terms stay small far from the origin.
    double twice_area = 0.0;
    for (std::size_t i = 1; i + 1 < outline.size(); ++i) {
        const glm::dvec2 a = outline[i] - outline[0];
        const glm::dvec2 b = outline[i + 1] - outline[0];
        twice_area += a.x * b.y - b.x * a.y;
    }
    const bool clockwise = twice_area < 0.0;
    if (clockwise) {
        std::ranges::reverse(corners);
    }
    doc::Room room;
    room.outline_m = std::move(corners);
    room.floor_height_m = 0.0;
    room.ceiling_height_m = height_m;
    return Enclosure{std::move(room), clockwise};
}

// Whether two outlines run through the same points, exactly, in the same cyclic order, either way
// round.
bool same_outline(const std::vector<doc::Vec2>& a, const std::vector<doc::Vec2>& b) {
    const std::size_t n = a.size();
    if (b.size() != n) {
        return false;
    }
    for (std::size_t shift = 0; shift < n; ++shift) {
        bool forward = true;
        bool backward = true;
        for (std::size_t i = 0; i < n && (forward || backward); ++i) {
            forward = forward && a[i] == b[(shift + i) % n];
            backward = backward && a[i] == b[(shift + n - i) % n];
        }
        if (forward || backward) {
            return true;
        }
    }
    return false;
}

// Whether the document has a room on the floor at 0 with this outline: walls drawn around a room
// that had none.
bool has_room(const doc::Document& document, const std::vector<doc::Vec2>& outline) {
    return std::ranges::any_of(document.entities(), [&](const auto& item) {
        const std::optional<doc::Room>& room = item.second.room;
        return room && room->floor_height_m == 0.0 && same_outline(room->outline_m, outline);
    });
}

// Whether anything is placed on or cut into the wall: an opening, or a placement on it or hosted
// by it, which turning the wall would move to its other face.
bool referred_to(const doc::Document& document, const doc::Uuid& wall) {
    return std::ranges::any_of(document.entities(), [&](const auto& item) {
        const doc::Entity& entity = item.second;
        if (entity.opening && entity.opening->wall == wall) {
            return true;
        }
        if (!entity.placement) {
            return false;
        }
        if (const auto* on_wall = std::get_if<doc::OnWall>(&*entity.placement)) {
            return on_wall->wall == wall;
        }
        const auto* on_host = std::get_if<doc::OnHost>(&*entity.placement);
        return on_host != nullptr && on_host->host == wall;
    });
}

} // namespace

WallTool::WallTool(doc::IdGenerator& ids, WallToolSettings settings)
    : ids_(&ids), settings_(settings) {
    detail::check_length("WallTool", "the height", settings.height_m);
    detail::check_length("WallTool", "the thickness", settings.thickness_m);
}

ToolResponse WallTool::handle(const InputEvent& event, const doc::Document& document) {
    if (const auto* pointer = std::get_if<PointerEvent>(&event)) {
        return on_pointer(*pointer, document);
    }
    if (const auto* key = std::get_if<KeyEvent>(&event)) {
        return on_key(key->key, document);
    }
    return on_typed(std::get<TypedEvent>(event).value, document);
}

Preview WallTool::preview() const {
    return preview_;
}

std::vector<Guide> WallTool::guides() const {
    return guides_;
}

void WallTool::cancel() {
    end_chain();
    pointer_.reset();
    preview_ = {};
    guides_.clear();
}

void WallTool::end_chain() {
    starts_.clear();
    walls_.clear();
}

ToolResponse WallTool::on_pointer(const PointerEvent& pointer, const doc::Document& document) {
    const bool move = pointer.action == PointerAction::move;
    if (!move &&
        (pointer.action != PointerAction::press || pointer.button != PointerButton::primary)) {
        return {};
    }
    const std::optional<glm::dvec2> point = floor_point(pointer);
    if (!point) {
        return {};
    }
    const Snapped snapped = snap(*point, pointer.modifiers.snap_off, document);
    if (!is_finite(snapped.point)) {
        return {};
    }
    pointer_ = Pointer{*point, pointer.modifiers.snap_off};
    if (move) {
        aimed_ = !starts_.empty();
        update_view(document, snapped);
        return starts_.empty() ? ToolResponse{} : handled();
    }
    return click(snapped.value(), document);
}

ToolResponse WallTool::on_key(Key key, const doc::Document& document) {
    if (key == Key::enter) {
        if (!pointer_) {
            return {};
        }
        if (!starts_.empty() && !aimed_) {
            return handled("Point to where the wall should end, or type its length.");
        }
        return click(snap(pointer_->point_m, pointer_->snap_off, document).value(), document);
    }
    if (starts_.empty()) {
        return {};
    }
    if (key == Key::escape || walls_.empty()) {
        end_chain(); // Escape, or Backspace with only a start
        update_view(document);
        return handled();
    }
    // Backspace: the wall being drawn starts where the last wall drawn started.
    const doc::Uuid last = walls_.back();
    walls_.pop_back();
    starts_.pop_back();
    aimed_ = false;
    ToolResponse response = handled();
    if (document.find_entity(last) != nullptr) {
        response.transaction.emplace(document, "Take back wall");
        response.transaction->remove_entity(last);
    }
    update_view(document);
    return response;
}

ToolResponse WallTool::on_typed(const TypedValue& typed, const doc::Document& document) {
    if (starts_.empty() || typed.field != TypedField::length) {
        return {};
    }
    if (!(typed.value_m > 0.0)) {
        return handled("A wall must be longer than 0: type a length greater than 0.");
    }
    const glm::dvec2 start = detail::to_glm(starts_.back());
    glm::dvec2 direction = reference_direction();
    if (pointer_ && aimed_) {
        const Snapped snapped = snap(pointer_->point_m, pointer_->snap_off, document);
        direction = snapped.direction ? *snapped.direction
                                      : unit_direction(start, snapped.point).value_or(direction);
    }
    const glm::dvec2 end = start + direction * typed.value_m;
    if (!is_finite(end)) {
        return handled("That length is too long for a wall.");
    }
    const std::optional<doc::Vec2> join =
        nearest_end(document, end, wall_typed_join_m, starts_.back());
    return click(join ? *join : doc::Vec2{end.x, end.y}, document);
}

ToolResponse WallTool::click(const doc::Vec2& end, const doc::Document& document) {
    if (starts_.empty()) {
        starts_.push_back(end);
        aimed_ = false;
        update_view(document);
        return handled();
    }
    const doc::Vec2 start = starts_.back();
    if (end == start) {
        return handled("A wall needs two different ends: end it away from where it starts.");
    }

    doc::Entity entity = new_wall(document, start, end);
    if (std::string problem = wall_problem(document, *entity.wall); !problem.empty()) {
        return handled(std::move(problem));
    }

    const bool closes = end == starts_.front() && walls_.size() >= 2;
    ToolResponse response = handled();
    std::optional<doc::Room> room;
    bool turn_chain = false; // a loop drawn clockwise, whose faces A look out until turned
    if (closes) {
        auto enclosed = enclosed_room(starts_, settings_.height_m);
        if (auto* problem = std::get_if<std::string>(&enclosed)) {
            response.warning = std::move(*problem);
        } else {
            Enclosure& enclosure = std::get<Enclosure>(enclosed);
            turn_chain = enclosure.clockwise;
            if (turn_chain && std::ranges::any_of(walls_, [&](const doc::Uuid& drawn) {
                    return referred_to(document, drawn);
                })) {
                turn_chain = false;
                response.warning = "These walls were drawn clockwise, so their faces A look out of "
                                   "the room; they were left so, because something already hangs "
                                   "on them.";
            }
            if (!has_room(document, enclosure.room.outline_m)) {
                room = std::move(enclosure.room);
            }
        }
    }
    doc::Transaction& transaction =
        response.transaction.emplace(document, room ? "Draw wall and room" : "Draw wall");
    const doc::Uuid id = next_id_ ? *next_id_ : ids_->next();
    next_id_.reset();
    if (turn_chain) {
        // Each wall runs the other way, so that face A, on the left of its line, looks into the
        // room; its ends keep their exact values, so the joints stay.
        std::swap(entity.wall->start_m, entity.wall->end_m);
        for (const doc::Uuid& drawn : walls_) {
            if (const doc::Entity* other = document.find_entity(drawn); other && other->wall) {
                doc::Wall turned = *other->wall;
                std::swap(turned.start_m, turned.end_m);
                transaction.set(drawn, std::move(turned));
            }
        }
    }
    transaction.add_entity(id, std::move(entity));
    if (room) {
        doc::Entity room_entity;
        room_entity.name = "Room";
        room_entity.room = std::move(room);
        transaction.add_entity(ids_->next(), std::move(room_entity));
    }
    if (closes) {
        end_chain();
    } else {
        walls_.push_back(id);
        starts_.push_back(end);
        aimed_ = false; // until the pointer moves, the next wall goes along the reference
    }
    update_view(document);
    return response;
}

WallTool::Snapped WallTool::snap(glm::dvec2 point, bool snap_off,
                                 const doc::Document& document) const {
    Snapped snapped{.point = point, .direction = {}, .guide = {}};
    if (snap_off) {
        return snapped;
    }
    const std::optional<doc::Vec2> start =
        starts_.empty() ? std::nullopt : std::optional(starts_.back());

    if (const std::optional<doc::Vec2> end =
            nearest_end(document, point, wall_endpoint_snap_m, start)) {
        snapped.point = detail::to_glm(*end); // copied exactly: value() gives *end back
        snapped.guide = Guide{.kind = GuideKind::endpoint,
                              .from_m = on_floor(point),
                              .to_m = on_floor(snapped.point),
                              .label = {}};
        return snapped;
    }

    if (start) {
        const glm::dvec2 from = detail::to_glm(*start);
        const glm::dvec2 offset = point - from;
        const double length_m = glm::length(offset);
        const glm::dvec2 ahead = reference_direction();
        const std::array<glm::dvec2, 4> axes{
            {ahead, {-ahead.y, ahead.x}, -ahead, {ahead.y, -ahead.x}}};
        for (const glm::dvec2& axis : axes) {
            // Within the angle when the length along the axis is at least length * cos(angle).
            if (const double along_m = glm::dot(offset, axis);
                length_m > 0.0 && along_m >= length_m * std::cos(wall_direction_snap_rad)) {
                snapped.point = from + axis * round_to_grid(along_m);
                snapped.direction = axis;
                snapped.guide = Guide{.kind = GuideKind::direction,
                                      .from_m = on_floor(from),
                                      .to_m = on_floor(snapped.point),
                                      .label = {}};
                return snapped;
            }
        }
    }

    snapped.point = {round_to_grid(point.x), round_to_grid(point.y)};
    return snapped;
}

doc::Entity WallTool::new_wall(const doc::Document& document, const doc::Vec2& start,
                               const doc::Vec2& end) const {
    std::string label = unused_wall_labels(document, 1).front();
    doc::Entity entity;
    entity.name = "Wall " + label;
    doc::Wall& wall = entity.wall.emplace();
    wall.start_m = start;
    wall.end_m = end;
    wall.height_m = settings_.height_m;
    wall.thickness_m = settings_.thickness_m;
    wall.label = std::move(label);
    return entity;
}

glm::dvec2 WallTool::reference_direction() const {
    const glm::dvec2 x_axis{1.0, 0.0};
    if (starts_.size() < 2) {
        return x_axis;
    }
    return unit_direction(detail::to_glm(starts_[starts_.size() - 2]),
                          detail::to_glm(starts_.back()))
        .value_or(x_axis);
}

void WallTool::update_view(const doc::Document& document) {
    if (!pointer_) {
        preview_ = {};
        guides_.clear();
        return;
    }
    update_view(document, snap(pointer_->point_m, pointer_->snap_off, document));
}

void WallTool::update_view(const doc::Document& document, const Snapped& snapped) {
    preview_ = {};
    guides_.clear();
    if (snapped.guide) {
        guides_.push_back(*snapped.guide);
    }
    if (starts_.empty() || snapped.value() == starts_.back()) {
        return;
    }
    const glm::dvec2 start = detail::to_glm(starts_.back());
    guides_.push_back(Guide{.kind = GuideKind::length,
                            .from_m = on_floor(start),
                            .to_m = on_floor(snapped.point),
                            .label = format_length(glm::distance(start, snapped.point),
                                                   document.settings().display_units)});

    if (!next_id_) {
        next_id_ = ids_->next();
    }
    preview_.entities.emplace(*next_id_, new_wall(document, starts_.back(), snapped.value()));
}

} // namespace cs::editor

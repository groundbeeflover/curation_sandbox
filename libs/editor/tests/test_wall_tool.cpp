// SPDX-License-Identifier: Apache-2.0

// The wall tool (#73, M2-02), from the issue's acceptance criteria as the owner's comments amend
// them, and from libs/editor/include/cs/editor/tools/wall_tool.hpp:
// - click to start, click to end; a length typed after the first click ("425" in a centimetre
//   project, or "4.25 m") makes a 4.25 m wall along the current direction;
// - ends snap to existing wall ends within 15 cm, copied bit for bit; directions to multiples of
//   90 degrees from the previous wall within 5 degrees; otherwise points to a 1 cm grid;
//   snap_off turns snapping off;
// - closing a loop makes a Room in the same transaction as the closing wall; walls are lettered
//   A, B, C in creation order; each wall is one transaction, so one undo step;
// - a scripted L-shaped room of six walls with typed lengths has every corner within 0.1 mm, its
//   meeting ends equal with ==, and geom::wall_meshes builds all six walls.
//
// The tool is driven as the viewport drives it: rays straight down onto the floor (a plan view),
// each response's transaction committed through doc::History before the next event, ids from a
// fixed IdGenerator. Coordinates in metres, z up, the floor at z = 0.

#include <cs/editor/tools/wall_tool.hpp>

#include <cs/editor/commands/hanging.hpp>
#include <cs/editor/commands/room.hpp>
#include <cs/editor/tool.hpp>

#include <cs/core/random.hpp>
#include <cs/doc/components.hpp>
#include <cs/doc/document.hpp>
#include <cs/doc/history.hpp>
#include <cs/doc/transaction.hpp>
#include <cs/doc/uuid.hpp>
#include <cs/geom/wall_face.hpp>
#include <cs/geom/walls.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <numbers>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace cs::editor;
using Catch::Matchers::WithinAbs;
using glm::dvec2;
using glm::dvec3;

namespace doc = cs::doc;
namespace geom = cs::geom;

namespace Catch {

// Ids and plan points in failure messages, as text; points to every digit, since ends are
// compared bit for bit.
template <> struct StringMaker<cs::doc::Uuid> {
    static std::string convert(const cs::doc::Uuid& id) { return id.to_string(); }
};

template <> struct StringMaker<cs::doc::Vec2> {
    static std::string convert(const cs::doc::Vec2& p) {
        std::ostringstream out;
        out << std::setprecision(17) << '(' << p.x << ", " << p.y << ')';
        return out.str();
    }
};

} // namespace Catch

namespace {

constexpr double pi = std::numbers::pi;
constexpr double deg = pi / 180.0;
constexpr double not_a_number = std::numeric_limits<double>::quiet_NaN();
constexpr double inf = std::numeric_limits<double>::infinity();

constexpr auto centimetres = doc::DisplayUnits::centimetres;
constexpr auto inches = doc::DisplayUnits::inches;

constexpr Modifiers snap_off{.snap_off = true};

// ---- Tolerances ------------------------------------------------------------------------------

// The issue's: every corner of the scripted L-shaped room within 0.1 mm of where it should be.
constexpr double issue_corner_m = 1e-4;

// Points the tool snaps (to the 1 cm grid, or along a snapped direction with its length rounded
// to 1 cm) or ends a typed length at: rounding x / 0.01 and multiplying back, or normalising and
// rotating a direction, errs by about 1e-15 m on these metre-sized values. A nanometre allows any
// order of operations and is still seven orders of magnitude below the grid, so any real
// snapping mistake fails.
constexpr double snapped_m = 1e-9;

// The point where a ray straight down meets the floor, used as it is (snap_off): its x and y are
// the ray's origin's, exact unless the tool normalises the direction first, which errs by an ulp
// or two. A picometre allows that and catches any snapping.
constexpr double ray_m = 1e-12;

// ---- The session -----------------------------------------------------------------------------

// New ids, the same in every run: a fixed seed and a clock stopped at one millisecond, so ids
// count up in the order they are made, and a map ordered by id lists walls in creation order.
doc::IdGenerator fixed_ids() {
    return doc::IdGenerator(cs::hash_seed(73, 0, 0, 0, 0),
                            [] { return std::int64_t{1'800'000'000'000}; });
}

doc::Document document_in(doc::DisplayUnits units) {
    doc::DocumentData data;
    data.settings.display_units = units;
    return doc::Document(std::move(data));
}

// What one event did, after its transaction (if any) was committed.
struct Step {
    bool handled = false;
    std::string warning;
    std::optional<std::string> transaction; // its name, when the response held one
    doc::ChangeList changes;                // what committing it changed
};

// A document, its history and a wall tool, as the viewport holds them.
struct Session {
    explicit Session(doc::Document document = {}, WallToolSettings settings = {})
        : history(std::move(document)), tool(ids, settings) {}

    doc::IdGenerator ids = fixed_ids();
    doc::History history;
    WallTool tool;

    const doc::Document& document() const { return history.document(); }

    // Hands the event to the tool with the document as it is now. The tool commits nothing
    // itself; a transaction in its response is made for this document and is committed here,
    // through History, before the next event.
    Step send(const InputEvent& event) {
        const std::uint64_t revision = history.document().revision();
        const std::size_t undo_count = history.undo_count();
        ToolResponse response = tool.handle(event, history.document());
        CHECK(history.document().revision() == revision);
        CHECK(history.undo_count() == undo_count);
        Step step;
        step.handled = response.handled;
        step.warning = response.warning;
        if (response.transaction) {
            CHECK(&response.transaction->document() == &history.document());
            step.transaction = response.transaction->name();
            step.changes = history.commit(std::move(*response.transaction));
        }
        return step;
    }
};

// ---- Events ----------------------------------------------------------------------------------

// A ray straight down from 1.6 m onto the floor point (x, y): a plan view's ray.
PointerEvent down_onto(PointerAction action, PointerButton button, double x_m, double y_m,
                       Modifiers modifiers = {}) {
    return PointerEvent{.action = action,
                        .button = button,
                        .ray_origin_m = {x_m, y_m, 1.6},
                        .ray_direction = {0.0, 0.0, -1.0},
                        .modifiers = modifiers};
}

PointerEvent press_at(double x_m, double y_m, Modifiers modifiers = {}) {
    return down_onto(PointerAction::press, PointerButton::primary, x_m, y_m, modifiers);
}

PointerEvent move_to(double x_m, double y_m, Modifiers modifiers = {}) {
    return down_onto(PointerAction::move, PointerButton::none, x_m, y_m, modifiers);
}

PointerEvent press_at(dvec2 p, Modifiers modifiers = {}) {
    return press_at(p.x, p.y, modifiers);
}

PointerEvent move_to(dvec2 p, Modifiers modifiers = {}) {
    return move_to(p.x, p.y, modifiers);
}

KeyEvent key(Key which) {
    KeyEvent event;
    event.key = which;
    return event;
}

// What the curator typed in the measurements box, read as the viewport reads it.
TypedEvent typed(std::string_view text, doc::DisplayUnits units) {
    INFO("typed: \"" << text << "\"");
    const std::optional<TypedValue> value = parse_typed_value(text, units);
    REQUIRE(value.has_value());
    return TypedEvent{.value = *value};
}

TypedEvent typed_value(TypedField field, double value_m) {
    return TypedEvent{.value = {.field = field, .value_m = value_m}};
}

// ---- The document ----------------------------------------------------------------------------

dvec2 plan(const doc::Vec2& p) {
    return {p.x, p.y};
}

// The document's walls, oldest first.
std::vector<doc::Uuid> wall_ids(const doc::Document& document) {
    std::vector<doc::Uuid> ids;
    for (const auto& [id, entity] : document.entities()) {
        if (entity.wall) {
            ids.push_back(id);
        }
    }
    return ids;
}

const doc::Entity& entity_of(const doc::Document& document, const doc::Uuid& id) {
    const doc::Entity* entity = document.find_entity(id);
    REQUIRE(entity != nullptr);
    return *entity;
}

const doc::Wall& wall_of(const doc::Document& document, const doc::Uuid& id) {
    const doc::Entity& entity = entity_of(document, id);
    REQUIRE(entity.wall.has_value());
    return *entity.wall;
}

// The newest wall: ids count up, so the last in id order.
const doc::Wall& newest_wall(const doc::Document& document) {
    const std::vector<doc::Uuid> ids = wall_ids(document);
    REQUIRE_FALSE(ids.empty());
    return wall_of(document, ids.back());
}

std::vector<doc::Uuid> room_ids(const doc::Document& document) {
    std::vector<doc::Uuid> ids;
    for (const auto& [id, entity] : document.entities()) {
        if (entity.room) {
            ids.push_back(id);
        }
    }
    return ids;
}

// A wall with only these members set; the others (centre line, finishes) absent.
doc::Wall wall_from(doc::Vec2 start_m, doc::Vec2 end_m, double height_m, double thickness_m,
                    std::string label) {
    doc::Wall wall;
    wall.start_m = start_m;
    wall.end_m = end_m;
    wall.height_m = height_m;
    wall.thickness_m = thickness_m;
    wall.label = std::move(label);
    return wall;
}

// Adds a wall as another command would have, 3.5 m high and default_wall_thickness_m thick, with
// an id from the session's generator.
doc::Uuid add_wall(Session& session, doc::Vec2 start_m, doc::Vec2 end_m, const std::string& label) {
    const doc::Uuid id = session.ids.next();
    doc::Transaction add(session.history.document(), "Add wall");
    doc::Entity entity;
    entity.name = "Wall " + label;
    entity.wall = wall_from(start_m, end_m, 3.5, default_wall_thickness_m, label);
    add.add_entity(id, std::move(entity));
    session.history.commit(std::move(add));
    return id;
}

geom::Wall to_geom(const doc::Wall& wall) {
    return geom::Wall{.start_m = plan(wall.start_m),
                      .end_m = plan(wall.end_m),
                      .height_m = wall.height_m,
                      .thickness_m = wall.thickness_m,
                      .openings = {}};
}

std::vector<geom::Wall> geom_walls(const doc::Document& document) {
    std::vector<geom::Wall> walls;
    for (const doc::Uuid& id : wall_ids(document)) {
        walls.push_back(to_geom(wall_of(document, id)));
    }
    return walls;
}

// geom's sentence for a wall added to the document's walls: what the tool must show when it
// refuses it (wall_tool.hpp, Refusals).
std::string geom_problem_of_new(const doc::Document& document, const doc::Wall& added) {
    std::vector<geom::Wall> walls = geom_walls(document);
    walls.push_back(to_geom(added));
    const std::vector<geom::BuiltWall> built = geom::wall_meshes(walls);
    REQUIRE(built.size() == walls.size());
    return built.back().problem;
}

doc::Wall drawn_wall(doc::Vec2 start_m, doc::Vec2 end_m) {
    return wall_from(start_m, end_m, WallToolSettings{}.height_m, WallToolSettings{}.thickness_m,
                     {});
}

// ---- Checks ----------------------------------------------------------------------------------

void check_near(const doc::Vec2& actual, dvec2 expected, double tolerance_m) {
    INFO("actual " << Catch::StringMaker<doc::Vec2>::convert(actual) << ", expected (" << expected.x
                   << ", " << expected.y << ")");
    CHECK_THAT(actual.x, WithinAbs(expected.x, tolerance_m));
    CHECK_THAT(actual.y, WithinAbs(expected.y, tolerance_m));
}

void check_near(dvec3 actual, dvec3 expected, double tolerance_m) {
    CHECK_THAT(actual.x, WithinAbs(expected.x, tolerance_m));
    CHECK_THAT(actual.y, WithinAbs(expected.y, tolerance_m));
    CHECK_THAT(actual.z, WithinAbs(expected.z, tolerance_m));
}

// An entity as the tool adds a wall: named "Wall <label>", with only a Wall from start to end
// (within the tolerance), labelled, of the settings' height and thickness, and nothing else set.
void check_wall_entity(const doc::Entity& entity, const std::string& label, dvec2 start_m,
                       dvec2 end_m, double tolerance_m, WallToolSettings settings = {}) {
    REQUIRE(entity.wall.has_value());
    check_near(entity.wall->start_m, start_m, tolerance_m);
    check_near(entity.wall->end_m, end_m, tolerance_m);
    doc::Entity expected;
    expected.name = "Wall " + label;
    expected.wall = wall_from(entity.wall->start_m, entity.wall->end_m, settings.height_m,
                              settings.thickness_m, label);
    CHECK(entity == expected);
}

// A step that made one wall: a transaction named "Draw wall" that added one entity with a Wall.
void check_drew_one_wall(const Step& step) {
    CHECK(step.handled);
    CHECK(step.warning.empty());
    REQUIRE(step.transaction.has_value());
    CHECK(*step.transaction == "Draw wall");
    REQUIRE(step.changes.entities.size() == 1);
    CHECK(step.changes.entities[0].kind == doc::ChangeKind::added);
    REQUIRE(step.changes.components.size() == 1);
    CHECK(step.changes.components[0].component == doc::ComponentKind::wall);
    CHECK(step.changes.components[0].kind == doc::ChangeKind::added);
}

// A step the tool used and finished nothing with: a chain started, a pointer moved.
void check_nothing_finished(const Step& step) {
    CHECK(step.handled);
    CHECK_FALSE(step.transaction.has_value());
    CHECK(step.warning.empty());
}

// A step the tool refused: handled, a warning, no transaction.
void check_refused(const Step& step) {
    CHECK(step.handled);
    CHECK_FALSE(step.transaction.has_value());
    CHECK_FALSE(step.warning.empty());
}

void check_not_handled(const Step& step) {
    CHECK_FALSE(step.handled);
    CHECK_FALSE(step.transaction.has_value());
}

// Whether `actual` is `expected` starting at another point, in the same cyclic order, each point
// equal bit for bit.
bool is_rotation_of(const std::vector<doc::Vec2>& actual, const std::vector<doc::Vec2>& expected) {
    if (actual.size() != expected.size()) {
        return false;
    }
    const std::size_t n = expected.size();
    for (std::size_t shift = 0; shift < n; ++shift) {
        bool all = true;
        for (std::size_t i = 0; i < n && all; ++i) {
            all = actual[i] == expected[(i + shift) % n];
        }
        if (all) {
            return true;
        }
    }
    return n == 0;
}

// The shoelace formula: positive when the outline runs anticlockwise seen from above.
double signed_area(const std::vector<doc::Vec2>& outline) {
    double twice = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const doc::Vec2& a = outline[i];
        const doc::Vec2& b = outline[(i + 1) % outline.size()];
        twice += a.x * b.y - b.x * a.y;
    }
    return twice / 2.0;
}

// The starts of the document's walls, oldest first: a closed chain's outline.
std::vector<doc::Vec2> wall_starts(const doc::Document& document) {
    std::vector<doc::Vec2> starts;
    for (const doc::Uuid& id : wall_ids(document)) {
        starts.push_back(wall_of(document, id).start_m);
    }
    return starts;
}

// Draws the closed chain of `corners` with one press at each, then a press `closing_offset` from
// the first corner, which the endpoint snap takes to the first wall's start.
Step draw_loop(Session& session, const std::vector<dvec2>& corners, dvec2 closing_offset) {
    for (const dvec2& corner : corners) {
        const Step step = session.send(press_at(corner));
        CHECK(step.handled);
        CHECK(step.warning.empty());
    }
    return session.send(press_at(corners.front() + closing_offset));
}

} // namespace

// ---- The tool and its settings ---------------------------------------------------------------

TEST_CASE("wall tool: named Wall; snapping constants as ADR 0006 and the issue give them; walls "
          "3.5 m high and default_wall_thickness_m thick by default",
          "[editor][wall_tool]") {
    CHECK(wall_endpoint_snap_m == 0.15);
    // 5 degrees in radians: one multiplication and one division, rounding of about 1e-17 rad.
    CHECK_THAT(wall_direction_snap_rad, WithinAbs(5.0 * deg, 1e-15));
    CHECK(wall_grid_m == 0.01);
    CHECK(wall_typed_join_m == 1e-4);

    const WallToolSettings defaults;
    CHECK(defaults.height_m == 3.5);
    CHECK(defaults.thickness_m == default_wall_thickness_m);

    doc::IdGenerator ids = fixed_ids();
    WallTool wall_tool(ids);
    const Tool& tool = wall_tool;
    CHECK(tool.name() == "Wall");
    CHECK(tool.preview().empty());
    CHECK(tool.guides().empty());
}

TEST_CASE("wall tool settings: a height or thickness that is not finite and greater than 0 "
          "throws std::invalid_argument",
          "[editor][wall_tool]") {
    doc::IdGenerator ids = fixed_ids();
    for (const double bad : {0.0, -0.0, -1.0, -1e-9, not_a_number, inf, -inf}) {
        INFO("value " << bad);
        CHECK_THROWS_AS(WallTool(ids, WallToolSettings{.height_m = bad, .thickness_m = 0.1}),
                        std::invalid_argument);
        CHECK_THROWS_AS(WallTool(ids, WallToolSettings{.height_m = 3.5, .thickness_m = bad}),
                        std::invalid_argument);
    }
    CHECK_NOTHROW(WallTool(ids, WallToolSettings{.height_m = 1e-3, .thickness_m = 1e-3}));
    CHECK_NOTHROW(WallTool(ids, WallToolSettings{.height_m = 30.0, .thickness_m = 2.0}));
}

TEST_CASE("wall tool settings: walls take the settings' height and thickness, and a closed "
          "room's ceiling is at that height",
          "[editor][wall_tool]") {
    const WallToolSettings settings{.height_m = 4.2, .thickness_m = 0.2};
    Session s(doc::Document{}, settings);

    const Step closed = draw_loop(s, {{0.0, 0.0}, {5.0, 0.0}, {0.0, 5.0}}, {0.03, 0.02});
    REQUIRE(closed.transaction.has_value());
    CHECK(*closed.transaction == "Draw wall and room");
    const std::vector<doc::Uuid> walls = wall_ids(s.document());
    REQUIRE(walls.size() == 3);
    const std::vector<std::string> labels = {"A", "B", "C"};
    const std::vector<dvec2> corners = {{0.0, 0.0}, {5.0, 0.0}, {0.0, 5.0}};
    for (std::size_t i = 0; i < 3; ++i) {
        check_wall_entity(entity_of(s.document(), walls[i]), labels[i], corners[i],
                          corners[(i + 1) % 3], snapped_m, settings);
    }
    const std::vector<doc::Uuid> rooms = room_ids(s.document());
    REQUIRE(rooms.size() == 1);
    const doc::Room& room = *entity_of(s.document(), rooms[0]).room;
    CHECK(room.floor_height_m == 0.0);
    CHECK(room.ceiling_height_m == 4.2);
}

// ---- Click to start, click to end (criterion 1) ----------------------------------------------

TEST_CASE("criterion 1, click to start, click to end: the first press starts a chain and "
          "finishes nothing; the second makes wall A in one transaction, Draw wall",
          "[editor][wall_tool]") {
    Session s;

    const Step started = s.send(press_at(1.0, 1.0));
    check_nothing_finished(started);
    CHECK(s.document().entities().empty());

    const Step ended = s.send(press_at(4.0, 1.0));
    check_drew_one_wall(ended);
    CHECK(s.history.undo_count() == 1);
    CHECK(s.history.undo_name().value_or("") == "Draw wall");
    const std::vector<doc::Uuid> walls = wall_ids(s.document());
    REQUIRE(walls.size() == 1);
    CHECK(ended.changes.entities[0].entity == walls[0]);
    check_wall_entity(entity_of(s.document(), walls[0]), "A", {1.0, 1.0}, {4.0, 1.0}, snapped_m);

    // The next wall of the chain starts at a copy of the end of the one before it, so that
    // geom::wall_meshes joins them.
    const Step next = s.send(press_at(4.0, 3.0));
    check_drew_one_wall(next);
    const std::vector<doc::Uuid> both = wall_ids(s.document());
    REQUIRE(both.size() == 2);
    const doc::Wall& a = wall_of(s.document(), both[0]);
    const doc::Wall& b = wall_of(s.document(), both[1]);
    CHECK(b.start_m == a.end_m);
    check_wall_entity(entity_of(s.document(), both[1]), "B", {4.0, 1.0}, {4.0, 3.0}, snapped_m);
}

TEST_CASE("criterion 1, click to end: Enter ends the wall at the last snapped pointer position, "
          "as a press there would",
          "[editor][wall_tool]") {
    Session s;
    check_nothing_finished(s.send(press_at(1.0, 1.0)));
    // (1.5, 2) from the start, 53 degrees from the x axis: no direction snap; on the grid.
    check_nothing_finished(s.send(move_to(2.5, 3.0)));
    const Step entered = s.send(key(Key::enter));
    check_drew_one_wall(entered);
    REQUIRE(wall_ids(s.document()).size() == 1);
    check_wall_entity(entity_of(s.document(), wall_ids(s.document())[0]), "A", {1.0, 1.0},
                      {2.5, 3.0}, snapped_m);
}

TEST_CASE("Enter after a typed wall, before the pointer moves, ends no wall at the pointer aimed "
          "from the earlier start; after a move it does",
          "[editor][wall_tool]") {
    Session s;
    check_nothing_finished(s.send(press_at(0.0, 0.0)));
    check_nothing_finished(s.send(move_to(6.0, 0.0)));
    check_drew_one_wall(s.send(typed("425", centimetres)));
    // The pointer, still at (6, 0), was aimed from (0, 0) to give wall A its direction, not to end
    // a wall from (4.25, 0) there.
    check_refused(s.send(key(Key::enter)));
    CHECK(wall_ids(s.document()).size() == 1);

    check_nothing_finished(s.send(move_to(4.25, 2.0)));
    check_drew_one_wall(s.send(key(Key::enter)));
    const doc::Wall& b = newest_wall(s.document());
    CHECK(b.start_m == doc::Vec2{4.25, 0.0});
    check_near(b.end_m, {4.25, 2.0}, snapped_m);
}

TEST_CASE("criterion 1 as amended, typed length: '425' in a centimetre project, or '4.25 m', "
          "after the first click makes a 4.25 m wall along the current direction",
          "[editor][wall_tool]") {
    for (const std::string_view text : {"425", "4.25 m", "4250 mm", "425 cm"}) {
        INFO("typed \"" << text << "\"");
        Session s; // display units: centimetres, the default
        REQUIRE(s.document().settings().display_units == centimetres);
        check_nothing_finished(s.send(press_at(1.0, 1.0)));
        // 0.03 m off over 1 m: 1.7 degrees from the x axis, so the direction snaps to +x.
        check_nothing_finished(s.send(move_to(2.0, 1.03)));
        const Step step = s.send(typed(text, centimetres));
        check_drew_one_wall(step);
        REQUIRE(wall_ids(s.document()).size() == 1);
        const std::vector<doc::Uuid> walls = wall_ids(s.document());
        const doc::Entity& wall = entity_of(s.document(), walls[0]);
        // 1 + 4.25 = 5.25 along +x from the start.
        check_wall_entity(wall, "A", {1.0, 1.0}, {5.25, 1.0}, snapped_m);
        CHECK_THAT(glm::length(plan(wall.wall->end_m) - plan(wall.wall->start_m)),
                   WithinAbs(4.25, snapped_m));
    }
}

TEST_CASE("criterion 1 as amended: a bare '4.25' in a centimetre project is 4.25 cm, not 4.25 m",
          "[editor][wall_tool]") {
    Session s;
    check_nothing_finished(s.send(press_at(1.0, 1.0)));
    check_drew_one_wall(s.send(typed("4.25", centimetres)));
    // The pointer has not left the start: along the x axis.
    check_near(newest_wall(s.document()).end_m, {1.0425, 1.0}, snapped_m);
}

TEST_CASE("typed length: in an inches project a bare '36' is 36 in, 0.9144 m",
          "[editor][wall_tool]") {
    Session s(document_in(inches));
    check_nothing_finished(s.send(press_at(0.0, 0.0)));
    check_drew_one_wall(s.send(typed("36", inches)));
    // The inch is 0.0254 m exactly: 36 in = 0.9144 m, along the x axis.
    check_near(newest_wall(s.document()).end_m, {0.9144, 0.0}, snapped_m);
}

TEST_CASE("typed length: the direction is from the start to the last snapped pointer position",
          "[editor][wall_tool]") {
    Session s;
    check_nothing_finished(s.send(press_at(1.0, 1.0)));
    // (3, 4) from the start: a 3-4-5 triangle, 53.13 degrees from the x axis, 36.87 from the y
    // axis, so no direction snap.
    check_nothing_finished(s.send(move_to(4.0, 5.0)));
    check_drew_one_wall(s.send(typed("250", centimetres)));
    // 2.5 m along (0.6, 0.8): (1 + 1.5, 1 + 2).
    check_near(newest_wall(s.document()).end_m, {2.5, 3.0}, snapped_m);
}

TEST_CASE("typed length: with the pointer not away from the start, along the reference "
          "direction: the x axis for a chain's first wall, the previous wall for the next",
          "[editor][wall_tool]") {
    SECTION("the first wall of a chain: the x axis") {
        Session s;
        check_nothing_finished(s.send(press_at(0.0, 0.0)));
        check_drew_one_wall(s.send(typed("300", centimetres)));
        check_near(newest_wall(s.document()).end_m, {3.0, 0.0}, snapped_m);
    }
    SECTION("the next wall: the previous wall's direction") {
        Session s;
        check_nothing_finished(s.send(press_at(0.0, 0.0)));
        // Wall A to (3, 4), ended by a press there: the pointer is now at the next wall's start.
        check_drew_one_wall(s.send(press_at(3.0, 4.0)));
        check_drew_one_wall(s.send(typed("500", centimetres)));
        // 5 m on along (0.6, 0.8): (3 + 3, 4 + 4).
        const doc::Wall& b = newest_wall(s.document());
        check_near(b.start_m, {3.0, 4.0}, snapped_m);
        check_near(b.end_m, {6.0, 8.0}, snapped_m);
    }
    SECTION("lengths typed one after another without moving: on along the previous wall, not "
            "back towards the pointer aimed from the earlier start") {
        Session s;
        check_nothing_finished(s.send(press_at(0.0, 0.0)));
        check_nothing_finished(s.send(move_to(3.0, 0.0)));
        check_drew_one_wall(s.send(typed("425", centimetres)));
        // The pointer, still at (3, 0), lies behind the new start (4.25, 0).
        check_drew_one_wall(s.send(typed("300", centimetres)));
        const doc::Wall& b = newest_wall(s.document());
        check_near(b.start_m, {4.25, 0.0}, snapped_m);
        check_near(b.end_m, {7.25, 0.0}, snapped_m);
    }
}

TEST_CASE("typed length: a typed end within wall_typed_join_m of an existing wall's end is that "
          "end, copied; one farther off is not",
          "[editor][wall_tool]") {
    SECTION("0.058 mm off: joined") {
        Session s;
        // An end 0.05 mm along x and 0.03 mm along y from where 4 m typed from (1, 0) lands:
        // sqrt(0.05^2 + 0.03^2) = 0.058 mm, under 0.1 mm.
        const doc::Vec2 end{5.00005, 0.00003};
        add_wall(s, end, {5.00005, 3.0}, "A");
        check_nothing_finished(s.send(press_at(1.0, 0.0)));
        check_drew_one_wall(s.send(typed("400", centimetres)));
        CHECK(newest_wall(s.document()).end_m == end);
        // Joined, the two walls build.
        for (const geom::BuiltWall& built : geom::wall_meshes(geom_walls(s.document()))) {
            CHECK(built.problem.empty());
        }
    }
    SECTION("0.2 mm off: not joined") {
        Session s;
        const doc::Vec2 end{5.0, 0.0002};
        add_wall(s, end, {5.0, 3.0}, "A");
        check_nothing_finished(s.send(press_at(1.0, 0.0)));
        check_drew_one_wall(s.send(typed("400", centimetres)));
        const doc::Wall& drawn = newest_wall(s.document());
        CHECK_FALSE(drawn.end_m == end);
        check_near(drawn.end_m, {5.0, 0.0}, snapped_m);
    }
}

// ---- Snapping (criterion 2) ------------------------------------------------------------------

TEST_CASE("criterion 2, endpoint snap: a point within 15 cm of a wall's end takes that end's "
          "value bit for bit, at the start of a chain and at the end of a wall",
          "[editor][wall_tool]") {
    Session s;
    // Ends off the 1 cm grid, so a grid snap could not give them.
    const doc::Vec2 e1{2.0004123, 2.0007987};
    const doc::Vec2 e2{5.1234567, 4.9876543};
    add_wall(s, {-1.9876543, 2.0007987}, e1, "A");
    add_wall(s, e2, {5.1234567, 7.5}, "B");

    // 7 cm and 7 cm off: 9.9 cm from e1.
    check_nothing_finished(s.send(press_at(e1.x + 0.07, e1.y + 0.07)));
    // 6 cm and 8 cm off: 10 cm from e2.
    check_drew_one_wall(s.send(press_at(e2.x - 0.06, e2.y - 0.08)));
    const doc::Wall& drawn = newest_wall(s.document());
    CHECK(drawn.start_m == e1);
    CHECK(drawn.end_m == e2);
    CHECK(drawn.label == "C");
    // Joined at both ends, the three walls build.
    for (const geom::BuiltWall& built : geom::wall_meshes(geom_walls(s.document()))) {
        CHECK(built.problem.empty());
    }
}

TEST_CASE("criterion 2, endpoint snap: at 14.9 cm the end is taken, at 15.1 cm the grid",
          "[editor][wall_tool]") {
    const doc::Vec2 end{2.0004123, 2.0007987};
    SECTION("14.9 cm") {
        Session s;
        add_wall(s, {0.0004123, 2.0007987}, end, "A");
        check_nothing_finished(s.send(press_at(end.x + 0.149, end.y)));
        check_drew_one_wall(s.send(press_at(2.0004123, 5.0)));
        CHECK(newest_wall(s.document()).start_m == end);
    }
    SECTION("15.1 cm") {
        Session s;
        add_wall(s, {0.0004123, 2.0007987}, end, "A");
        check_nothing_finished(s.send(press_at(end.x + 0.151, end.y)));
        check_drew_one_wall(s.send(press_at(2.15, 5.0)));
        const doc::Wall& drawn = newest_wall(s.document());
        CHECK_FALSE(drawn.start_m == end);
        // (2.1514123, 2.0007987) on the 1 cm grid.
        check_near(drawn.start_m, {2.15, 2.0}, snapped_m);
    }
}

TEST_CASE("criterion 2, endpoint snap: the nearest of two ends within 15 cm",
          "[editor][wall_tool]") {
    // Two walls in line with a 20 cm gap between e1 and e2.
    const doc::Vec2 e1{2.0004123, 2.0007987};
    const doc::Vec2 e2{2.2004123, 2.0007987};
    SECTION("9 cm from e1, 11 cm from e2") {
        Session s;
        add_wall(s, {0.0004123, 2.0007987}, e1, "A");
        add_wall(s, e2, {4.2004123, 2.0007987}, "B");
        check_nothing_finished(s.send(press_at(e1.x + 0.09, e1.y + 0.001)));
        check_drew_one_wall(s.send(press_at(2.1, 4.0)));
        CHECK(newest_wall(s.document()).start_m == e1);
    }
    SECTION("12 cm from e1, 8 cm from e2") {
        Session s;
        add_wall(s, {0.0004123, 2.0007987}, e1, "A");
        add_wall(s, e2, {4.2004123, 2.0007987}, "B");
        check_nothing_finished(s.send(press_at(e1.x + 0.12, e1.y + 0.001)));
        check_drew_one_wall(s.send(press_at(2.1, 4.0)));
        CHECK(newest_wall(s.document()).start_m == e2);
    }
}

TEST_CASE("criterion 2, endpoint snap: the start of the wall being drawn is not a candidate",
          "[editor][wall_tool]") {
    Session s;
    const doc::Vec2 end{2.0004123, 2.0007987};
    add_wall(s, {0.0004123, 2.0007987}, end, "A");
    check_nothing_finished(s.send(press_at(end.x + 0.05, end.y)));
    // 10 cm from the start (6 cm and 8 cm off), which is also wall A's end: were it a candidate,
    // the end would be the start and the wall refused. It is not, so the point takes the grid:
    // 53 degrees from the x axis, no direction snap.
    const Step step = s.send(press_at(end.x + 0.06, end.y + 0.08));
    check_drew_one_wall(step);
    const doc::Wall& drawn = newest_wall(s.document());
    CHECK(drawn.start_m == end);
    check_near(drawn.end_m, {2.06, 2.08}, snapped_m);
}

TEST_CASE("criterion 2, endpoint snap: no snapping to the middle of a wall, only to its ends",
          "[editor][wall_tool]") {
    Session s;
    add_wall(s, {0.0, 0.0}, {4.0, 0.0}, "A");
    // 4.1 cm from the middle of wall A, 2 m from either end: the grid, not wall A's centre line.
    check_nothing_finished(s.send(press_at(2.0034, 0.0412)));
    check_drew_one_wall(s.send(press_at(2.0, 2.0)));
    check_near(newest_wall(s.document()).start_m, {2.0, 0.04}, snapped_m);
}

TEST_CASE("criterion 2: the endpoint snap comes before the direction snap", "[editor][wall_tool]") {
    Session s;
    const doc::Vec2 end{3.0003, 0.1203};
    add_wall(s, end, {3.0003, 3.0}, "A");
    check_nothing_finished(s.send(press_at(0.0, 0.0)));
    // (3, 0.02): 0.4 degrees from the x axis, which would snap the direction to (3, 0); and 10 cm
    // from wall A's end, which comes first.
    check_drew_one_wall(s.send(press_at(3.0, 0.02)));
    CHECK(newest_wall(s.document()).end_m == end);
}

TEST_CASE("criterion 2, direction snap: a chain's first wall within 5 degrees of a multiple of "
          "90 degrees from the x axis takes that direction; at 7 degrees the grid",
          "[editor][wall_tool]") {
    struct Case {
        dvec2 pointer;
        dvec2 end;
    };
    // Each pointer is 1 m and a bit from the start at (0, 0), so its distance and its projection
    // on the snapped direction both round to 1.00 m. atan(0.08) = 4.57 degrees; atan(0.123) =
    // 7.01 degrees.
    const std::vector<Case> cases = {
        {{1.0, 0.08}, {1.0, 0.0}},
        {{1.0, -0.08}, {1.0, 0.0}},
        {{0.08, 1.0}, {0.0, 1.0}},
        {{-1.0, 0.08}, {-1.0, 0.0}},
        {{-0.08, -1.0}, {0.0, -1.0}},
        {{1.0, 0.123}, {1.0, 0.12}}, // 7 degrees: the grid
        {{0.123, 1.0}, {0.12, 1.0}}, // 7 degrees from y: the grid
        // 1.22 degrees, 2.3461 m away: the length is rounded to 2.35 m along +x, where the grid
        // would have put it at y = 0.05.
        {{2.3456, 0.05}, {2.35, 0.0}},
    };
    for (const Case& c : cases) {
        INFO("pointer (" << c.pointer.x << ", " << c.pointer.y << ")");
        Session s;
        check_nothing_finished(s.send(press_at(0.0, 0.0)));
        check_drew_one_wall(s.send(press_at(c.pointer)));
        check_near(newest_wall(s.document()).end_m, c.end, snapped_m);
    }
}

TEST_CASE("criterion 2, direction snap: from the previous wall of the chain, not from the x axis",
          "[editor][wall_tool]") {
    // Wall A from (0, 0) to (2.6, 1.5): 29.98 degrees from the x axis, so no direction snap.
    const auto draw_a = [](Session& s) {
        check_nothing_finished(s.send(press_at(0.0, 0.0)));
        check_drew_one_wall(s.send(press_at(2.6, 1.5)));
    };
    const auto rotated = [](dvec2 v, double angle_rad) {
        return dvec2{v.x * std::cos(angle_rad) - v.y * std::sin(angle_rad),
                     v.x * std::sin(angle_rad) + v.y * std::cos(angle_rad)};
    };
    for (const double off_rad : {93.0 * deg, -88.0 * deg, 87.0 * deg, -92.0 * deg}) {
        INFO("pointer at " << off_rad / deg << " degrees from wall A");
        Session s;
        draw_a(s);
        const doc::Wall a = newest_wall(s.document());
        const dvec2 start = plan(a.end_m);
        const dvec2 along = glm::normalize(plan(a.end_m) - plan(a.start_m));
        // 2 m away, 2 or 3 degrees off a right angle to wall A: snapped onto the right angle, 2 m
        // on (2 cos 3 degrees = 1.997 m also rounds to 2.00).
        const double right_angle_rad = off_rad > 0.0 ? 90.0 * deg : -90.0 * deg;
        check_drew_one_wall(s.send(press_at(start + 2.0 * rotated(along, off_rad))));
        const doc::Wall& b = newest_wall(s.document());
        CHECK(b.start_m == a.end_m);
        check_near(b.end_m, start + 2.0 * rotated(along, right_angle_rad), snapped_m);
    }
    SECTION("2.9 degrees from the x axis but 27 from wall A: the grid") {
        Session s;
        draw_a(s);
        check_drew_one_wall(s.send(press_at(4.6012, 1.6034)));
        check_near(newest_wall(s.document()).end_m, {4.6, 1.6}, snapped_m);
    }
}

TEST_CASE("criterion 2, grid: a point that snaps to no end and no direction goes to the nearest "
          "1 cm in x and y",
          "[editor][wall_tool]") {
    SECTION("positive coordinates") {
        Session s;
        check_nothing_finished(s.send(press_at(1.234, 2.346)));
        // From (1.23, 2.35): (1.641, 1.654), 45.2 degrees, so no direction snap.
        check_drew_one_wall(s.send(press_at(2.871, 4.004)));
        const doc::Wall& drawn = newest_wall(s.document());
        check_near(drawn.start_m, {1.23, 2.35}, snapped_m);
        check_near(drawn.end_m, {2.87, 4.0}, snapped_m);
    }
    SECTION("negative coordinates") {
        Session s;
        check_nothing_finished(s.send(press_at(-1.234, -2.346)));
        check_drew_one_wall(s.send(press_at(-2.871, -4.004)));
        const doc::Wall& drawn = newest_wall(s.document());
        check_near(drawn.start_m, {-1.23, -2.35}, snapped_m);
        check_near(drawn.end_m, {-2.87, -4.0}, snapped_m);
    }
}

TEST_CASE("criterion 2, snap_off: the point under the pointer is used as it is, near an end, "
          "near a direction or between grid lines, and there is no snap guide",
          "[editor][wall_tool]") {
    Session s;
    const doc::Vec2 corner{5.0, 5.0};
    add_wall(s, corner, {7.0, 5.0}, "A");

    check_nothing_finished(s.send(press_at(1.2345, 0.6789, snap_off)));
    // 0.4 degrees from the x axis, between grid lines.
    check_nothing_finished(s.send(move_to(3.0012, 0.6801, snap_off)));
    const std::vector<Guide> guides = s.tool.guides();
    REQUIRE(guides.size() == 1);
    CHECK(guides[0].kind == GuideKind::length);
    check_near(guides[0].from_m, {1.2345, 0.6789, 0.0}, ray_m);
    check_near(guides[0].to_m, {3.0012, 0.6801, 0.0}, ray_m);

    check_drew_one_wall(s.send(press_at(3.0012, 0.6801, snap_off)));
    const doc::Wall first = newest_wall(s.document());
    check_near(first.start_m, {1.2345, 0.6789}, ray_m);
    check_near(first.end_m, {3.0012, 0.6801}, ray_m);

    // 6.4 cm from wall A's start.
    check_drew_one_wall(s.send(press_at(5.05, 5.04, snap_off)));
    const doc::Wall& second = newest_wall(s.document());
    CHECK(second.start_m == first.end_m);
    CHECK_FALSE(second.end_m == corner);
    check_near(second.end_m, {5.05, 5.04}, ray_m);
}

// ---- Closing a loop, labels and transactions (criterion 3) -----------------------------------

TEST_CASE("criterion 3, closing a loop: a press near the chain's first start ends the wall there "
          "exactly, and the same transaction, Draw wall and room, adds a Room whose outline is "
          "the walls' starts, its floor at 0 and its ceiling at the walls' height",
          "[editor][wall_tool]") {
    Session s;
    const std::vector<dvec2> corners = {{0.0, 0.0}, {4.0, 0.0}, {4.0, 3.0}, {0.0, 3.0}};
    // The closing press is 6.4 cm from (0, 0).
    const Step closed = draw_loop(s, corners, {0.05, 0.04});
    CHECK(closed.handled);
    CHECK(closed.warning.empty());
    REQUIRE(closed.transaction.has_value());
    CHECK(*closed.transaction == "Draw wall and room");
    REQUIRE(closed.changes.entities.size() == 2);
    CHECK(closed.changes.entities[0].kind == doc::ChangeKind::added);
    CHECK(closed.changes.entities[1].kind == doc::ChangeKind::added);
    // One undo step per wall; the room came with the last.
    CHECK(s.history.undo_count() == 4);

    const std::vector<doc::Uuid> walls = wall_ids(s.document());
    REQUIRE(walls.size() == 4);
    const std::vector<std::string> labels = {"A", "B", "C", "D"};
    for (std::size_t i = 0; i < 4; ++i) {
        check_wall_entity(entity_of(s.document(), walls[i]), labels[i], corners[i],
                          corners[(i + 1) % 4], snapped_m);
        // Ends meet bit for bit, the last wall's end a copy of the first wall's start.
        CHECK(wall_of(s.document(), walls[i]).end_m ==
              wall_of(s.document(), walls[(i + 1) % 4]).start_m);
    }

    const std::vector<doc::Uuid> rooms = room_ids(s.document());
    REQUIRE(rooms.size() == 1);
    doc::Entity expected_room;
    expected_room.name = "Room";
    expected_room.room.emplace();
    expected_room.room->outline_m = wall_starts(s.document());
    expected_room.room->floor_height_m = 0.0;
    expected_room.room->ceiling_height_m = WallToolSettings{}.height_m;
    CHECK(entity_of(s.document(), rooms[0]) == expected_room);
    // Drawn anticlockwise, so in order: 4 m x 3 m.
    // With each corner within 1e-9 m, the area is within 1e-9 m x the perimeter, 14 m.
    CHECK_THAT(signed_area(entity_of(s.document(), rooms[0]).room->outline_m),
               WithinAbs(12.0, snapped_m * 14.0));

    // Undo takes back the closing wall and the room in one step.
    CHECK(s.history.undo_name().value_or("") == "Draw wall and room");
    s.history.undo();
    CHECK(wall_ids(s.document()).size() == 3);
    CHECK(room_ids(s.document()).empty());
    s.history.redo();
    CHECK(wall_ids(s.document()).size() == 4);
    CHECK(room_ids(s.document()).size() == 1);
}

TEST_CASE("criterion 3, closing a loop ends the chain: nothing is previewed, Escape and "
          "Backspace are not handled, and the next press starts a new chain",
          "[editor][wall_tool]") {
    Session s;
    draw_loop(s, {{0.0, 0.0}, {4.0, 0.0}, {4.0, 3.0}, {0.0, 3.0}}, {0.05, 0.04});
    REQUIRE(room_ids(s.document()).size() == 1);
    CHECK(s.tool.preview().empty());
    check_not_handled(s.send(key(Key::escape)));
    check_not_handled(s.send(key(Key::backspace)));

    check_nothing_finished(s.send(press_at(10.0, 10.0)));
    check_drew_one_wall(s.send(press_at(12.0, 10.0)));
    const doc::Wall& next = newest_wall(s.document());
    check_near(next.start_m, {10.0, 10.0}, snapped_m);
    CHECK(next.label == "E");
}

TEST_CASE("criterion 3, closing a loop: three walls, two before the closing one, are enough",
          "[editor][wall_tool]") {
    Session s;
    const Step closed = draw_loop(s, {{0.0, 0.0}, {3.0, 0.0}, {0.0, 3.0}}, {0.03, 0.02});
    REQUIRE(closed.transaction.has_value());
    CHECK(*closed.transaction == "Draw wall and room");
    const std::vector<doc::Uuid> rooms = room_ids(s.document());
    REQUIRE(rooms.size() == 1);
    CHECK(entity_of(s.document(), rooms[0]).room->outline_m == wall_starts(s.document()));
}

TEST_CASE("criterion 3, closing a loop: a chain drawn clockwise has its outline turned "
          "anticlockwise",
          "[editor][wall_tool]") {
    Session s;
    const Step closed =
        draw_loop(s, {{0.0, 0.0}, {0.0, 3.0}, {4.0, 3.0}, {4.0, 0.0}}, {0.04, 0.05});
    REQUIRE(closed.transaction.has_value());
    CHECK(*closed.transaction == "Draw wall and room");

    const std::vector<doc::Vec2> starts = wall_starts(s.document());
    REQUIRE(starts.size() == 4);
    // The same corners, bit for bit, in the reverse cyclic order, starting at any of them.
    const std::vector<doc::Vec2> reversed = {starts[0], starts[3], starts[2], starts[1]};
    const std::vector<doc::Uuid> rooms = room_ids(s.document());
    REQUIRE(rooms.size() == 1);
    const std::vector<doc::Vec2>& outline = entity_of(s.document(), rooms[0]).room->outline_m;
    CHECK(is_rotation_of(outline, reversed));
    // With each corner within 1e-9 m, the area is within 1e-9 m x the perimeter, 14 m.
    CHECK_THAT(signed_area(outline), WithinAbs(12.0, snapped_m * 14.0));
}

TEST_CASE("criterion 3, closing a loop drawn clockwise turns its walls, so that every face A looks "
          "into the room and Add painting hangs inside it",
          "[editor][wall_tool]") {
    Session s;
    const std::vector<dvec2> corners{{0.0, 0.0}, {0.0, 3.0}, {4.0, 3.0}, {4.0, 0.0}};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        s.send(press_at(corners[i]));
    }
    const doc::Document before_closing = s.document();
    const Step closed = s.send(press_at(corners.front() + dvec2{0.04, 0.05}));
    REQUIRE(closed.transaction.has_value());
    CHECK(*closed.transaction == "Draw wall and room");

    const std::vector<doc::Uuid> walls = wall_ids(s.document());
    REQUIRE(walls.size() == 4);
    const dvec2 middle{2.0, 1.5};
    for (std::size_t i = 0; i < walls.size(); ++i) {
        const doc::Wall& wall = wall_of(s.document(), walls[i]);
        INFO("wall " << wall.label);
        // Lettered as drawn, each wall now runs the other way: from the corner after its drawn
        // start to that start, both copied exactly.
        CHECK(wall.label == wall_label(i));
        CHECK(wall.start_m == doc::Vec2{corners[(i + 1) % 4].x, corners[(i + 1) % 4].y});
        CHECK(wall.end_m == doc::Vec2{corners[i].x, corners[i].y});
        const geom::FaceFrame face_a = geom::wall_face_frame(plan(wall.start_m), plan(wall.end_m),
                                                             wall.thickness_m, geom::WallFace::a);
        const dvec3 to_middle = dvec3(middle, 0.0) - face_a.point(face_a.length_m / 2.0, 0.0);
        CHECK(glm::dot(face_a.normal, to_middle) > 0.0);
    }
    // Every end still meets the next wall's exactly, so the corners stay joined.
    for (std::size_t i = 0; i < walls.size(); ++i) {
        CHECK(wall_of(s.document(), walls[(i + 1) % 4]).end_m ==
              wall_of(s.document(), walls[i]).start_m);
    }
    for (const geom::BuiltWall& built : geom::wall_meshes(geom_walls(s.document()))) {
        CHECK(built.problem.empty());
    }

    // Add painting hangs on face A of wall A, now inside the room.
    const doc::AssetRef image{
        .sha256 = "26d3b28857e3da2b25625116fcf14d505ad4ff83944c83cdb74759ad56f23b6a",
        .extension = "png"};
    AddedWork added = add_work(s.document(), s.ids, image, 0.73, 0.92, "Test chart");
    s.history.commit(std::move(added.transaction));
    const doc::Entity& exhibit = entity_of(s.document(), added.exhibit);
    REQUIRE(exhibit.placement.has_value());
    const auto* on_wall = std::get_if<doc::OnWall>(&*exhibit.placement);
    REQUIRE(on_wall != nullptr);
    const doc::Wall& a = wall_of(s.document(), on_wall->wall);
    CHECK(a.label == "A");
    const geom::FaceFrame face = geom::wall_face_frame(
        plan(a.start_m), plan(a.end_m), a.thickness_m,
        on_wall->face == doc::WallFace::a ? geom::WallFace::a : geom::WallFace::b);
    const dvec3 centre =
        face.point(on_wall->distance_m, on_wall->centre_height_m, on_wall->stand_off_m);
    CHECK(centre.x > 0.0);
    CHECK(centre.x < 4.0);
    CHECK(centre.y > 0.0);
    CHECK(centre.y < 3.0);

    // Undoing Add painting, then the closing step, which goes back whole: the walls run as drawn.
    s.history.undo();
    s.history.undo();
    CHECK(s.document() == before_closing);
}

TEST_CASE("criterion 3, closing a loop drawn clockwise leaves its walls as drawn when something "
          "already hangs on one of them, and says so",
          "[editor][wall_tool]") {
    Session s;
    const std::vector<dvec2> corners{{0.0, 0.0}, {0.0, 3.0}, {4.0, 3.0}, {4.0, 0.0}};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        s.send(press_at(corners[i]));
    }
    // Add painting, a command rather than a tool event, run while the chain is open: it hangs on
    // face A of wall A, which then looks out of the room to be.
    const doc::AssetRef image{
        .sha256 = "26d3b28857e3da2b25625116fcf14d505ad4ff83944c83cdb74759ad56f23b6a",
        .extension = "png"};
    AddedWork added = add_work(s.document(), s.ids, image, 0.73, 0.92, "Test chart");
    s.history.commit(std::move(added.transaction));
    const std::vector<doc::Uuid> drawn = wall_ids(s.document());
    REQUIRE(drawn.size() == 3);
    const doc::Wall a_before = wall_of(s.document(), drawn[0]);
    const doc::Placement placed = *entity_of(s.document(), added.exhibit).placement;

    const Step closed = s.send(press_at(corners.front() + dvec2{0.04, 0.05}));
    REQUIRE(closed.transaction.has_value());
    CHECK(*closed.transaction == "Draw wall and room");
    CHECK_FALSE(closed.warning.empty());
    // Nothing turned: the work stays where it was hung.
    CHECK(wall_of(s.document(), drawn[0]) == a_before);
    CHECK(*entity_of(s.document(), added.exhibit).placement == placed);
    const std::vector<doc::Uuid> walls = wall_ids(s.document());
    REQUIRE(walls.size() == 4);
    CHECK(wall_of(s.document(), walls[3]).start_m == doc::Vec2{4.0, 0.0});
    CHECK(wall_of(s.document(), walls[3]).end_m == doc::Vec2{0.0, 0.0});
}

TEST_CASE("criterion 3, closing a loop drawn anticlockwise keeps its walls as drawn",
          "[editor][wall_tool]") {
    Session s;
    const Step closed =
        draw_loop(s, {{0.0, 0.0}, {4.0, 0.0}, {4.0, 3.0}, {0.0, 3.0}}, {0.04, 0.05});
    REQUIRE(closed.transaction.has_value());
    const std::vector<doc::Uuid> walls = wall_ids(s.document());
    REQUIRE(walls.size() == 4);
    CHECK(wall_of(s.document(), walls[0]).start_m == doc::Vec2{0.0, 0.0});
    CHECK(wall_of(s.document(), walls[0]).end_m == doc::Vec2{4.0, 0.0});
    CHECK(wall_of(s.document(), walls[3]).end_m == doc::Vec2{0.0, 0.0});
}

TEST_CASE("criterion 3, closing a loop: walls that cross make no room; the wall is added and the "
          "warning says so",
          "[editor][wall_tool]") {
    Session s;
    // A bow tie: (0, 0) to (2, 2) crosses (2, 0) to (0, 2) at (1, 1). Every joint is at 45
    // degrees, which geom builds; only the outline is not simple.
    const Step closed =
        draw_loop(s, {{0.0, 0.0}, {2.0, 2.0}, {2.0, 0.0}, {0.0, 2.0}}, {0.03, 0.03});
    CHECK(closed.handled);
    CHECK_FALSE(closed.warning.empty());
    REQUIRE(closed.transaction.has_value());
    REQUIRE(closed.changes.entities.size() == 1);
    CHECK(closed.changes.entities[0].kind == doc::ChangeKind::added);
    CHECK(room_ids(s.document()).empty());
    const std::vector<doc::Uuid> walls = wall_ids(s.document());
    REQUIRE(walls.size() == 4);
    CHECK(wall_of(s.document(), walls[3]).end_m == wall_of(s.document(), walls[0]).start_m);
}

TEST_CASE("criterion 3, closing a loop around a room that has no walls yet adds the walls and no "
          "second room",
          "[editor][wall_tool]") {
    // A room drawn without walls, as a project may hold one (M2-31 gives it walls of its own);
    // its outline runs clockwise from (6, 0), the walls are drawn anticlockwise from (0, 0).
    Session s;
    doc::Transaction add(s.document(), "Add room");
    doc::Entity entity;
    entity.name = "Gallery";
    doc::Room& room = entity.room.emplace();
    room.outline_m = {{6.0, 0.0}, {0.0, 0.0}, {0.0, 4.0}, {6.0, 4.0}};
    room.floor_height_m = 0.0;
    room.ceiling_height_m = 3.5;
    add.add_entity(s.ids.next(), std::move(entity));
    s.history.commit(std::move(add));

    const Step closed =
        draw_loop(s, {{0.0, 0.0}, {6.0, 0.0}, {6.0, 4.0}, {0.0, 4.0}}, {0.03, 0.03});
    CHECK(closed.handled);
    REQUIRE(closed.transaction.has_value());
    CHECK(*closed.transaction == "Draw wall");
    CHECK(closed.changes.entities.size() == 1);
    CHECK(room_ids(s.document()).size() == 1);
    CHECK(wall_ids(s.document()).size() == 4);
}

TEST_CASE("criterion 3, closing a loop: back to the first start after one wall is no loop; geom "
          "refuses the wall that runs back along the first, and its sentence is the warning",
          "[editor][wall_tool]") {
    Session s;
    check_nothing_finished(s.send(press_at(0.0, 0.0)));
    check_drew_one_wall(s.send(press_at(3.0, 0.0)));
    const doc::Wall a = newest_wall(s.document());

    const std::string expected = geom_problem_of_new(s.document(), drawn_wall(a.end_m, a.start_m));
    REQUIRE_FALSE(expected.empty());
    const Step refused = s.send(press_at(0.03, 0.02));
    CHECK(refused.handled);
    CHECK_FALSE(refused.transaction.has_value());
    CHECK(refused.warning == expected);
    CHECK(wall_ids(s.document()).size() == 1);
    CHECK(room_ids(s.document()).empty());

    // The wall is still being drawn from wall A's end.
    check_drew_one_wall(s.send(press_at(3.0, 2.0)));
    CHECK(newest_wall(s.document()).start_m == a.end_m);
}

TEST_CASE("criterion 3, labels: walls are lettered A, B, C in creation order and named after "
          "their letters",
          "[editor][wall_tool]") {
    Session s;
    check_nothing_finished(s.send(press_at(0.0, 0.0)));
    for (const dvec2 p : {dvec2{3.0, 0.0}, dvec2{3.0, 2.0}, dvec2{5.0, 2.0}}) {
        check_drew_one_wall(s.send(press_at(p)));
    }
    const std::vector<doc::Uuid> walls = wall_ids(s.document());
    REQUIRE(walls.size() == 3);
    const std::vector<std::string> labels = {"A", "B", "C"};
    for (std::size_t i = 0; i < 3; ++i) {
        const doc::Entity& entity = entity_of(s.document(), walls[i]);
        CHECK(entity.wall->label == labels[i]);
        CHECK(entity.name == "Wall " + labels[i]);
    }
}

TEST_CASE("criterion 3, labels: the tool's walls take the first labels no wall of the document "
          "has, continuing after the existing ones",
          "[editor][wall_tool]") {
    SECTION("after A and B: C, D") {
        Session s;
        add_wall(s, {10.0, 10.0}, {12.0, 10.0}, "A");
        add_wall(s, {10.0, 12.0}, {12.0, 12.0}, "B");
        check_nothing_finished(s.send(press_at(0.0, 0.0)));
        check_drew_one_wall(s.send(press_at(3.0, 0.0)));
        CHECK(newest_wall(s.document()).label == "C");
        check_drew_one_wall(s.send(press_at(3.0, 2.0)));
        CHECK(newest_wall(s.document()).label == "D");
    }
    SECTION("with A and C: B, then D, as unused_wall_labels gives them") {
        Session s;
        add_wall(s, {10.0, 10.0}, {12.0, 10.0}, "A");
        add_wall(s, {10.0, 12.0}, {12.0, 12.0}, "C");
        REQUIRE(unused_wall_labels(s.document(), 2) == std::vector<std::string>{"B", "D"});
        check_nothing_finished(s.send(press_at(0.0, 0.0)));
        check_drew_one_wall(s.send(press_at(3.0, 0.0)));
        CHECK(newest_wall(s.document()).label == "B");
        CHECK(entity_of(s.document(), wall_ids(s.document()).back()).name == "Wall B");
        check_drew_one_wall(s.send(press_at(3.0, 2.0)));
        CHECK(newest_wall(s.document()).label == "D");
    }
}

TEST_CASE("criterion 3, each wall is one transaction: one undo step each, undone newest first",
          "[editor][wall_tool]") {
    Session s;
    check_nothing_finished(s.send(press_at(0.0, 0.0)));
    check_drew_one_wall(s.send(press_at(3.0, 0.0)));
    const doc::Document one = s.document();
    check_drew_one_wall(s.send(press_at(3.0, 2.0)));
    const doc::Document two = s.document();
    check_drew_one_wall(s.send(press_at(5.0, 2.0)));
    const doc::Document three = s.document();

    CHECK(s.history.undo_count() == 3);
    CHECK(s.history.undo_name().value_or("") == "Draw wall");
    s.history.undo();
    CHECK(s.document() == two);
    CHECK(s.history.undo_name().value_or("") == "Draw wall");
    s.history.undo();
    CHECK(s.document() == one);
    s.history.undo();
    CHECK(s.document().entities().empty());
    s.history.redo();
    s.history.redo();
    s.history.redo();
    CHECK(s.document() == three);
}

// ---- The L-shaped room (criterion 4) ---------------------------------------------------------

TEST_CASE("criterion 4: an L-shaped room of six walls drawn with typed lengths has every corner "
          "within 0.1 mm, every pair of meeting ends equal bit for bit, a Room on the walls' "
          "ends, and geom::wall_meshes builds all six walls",
          "[editor][wall_tool]") {
    Session s;
    // The plan, anticlockwise from (0.13, 0.27), lengths in centimetres as a curator types them
    // (one in metres): a 6.37 m x 2.91 m bar with a 3.825 m x 2.03 m wing on its left half.
    //   A  +x  637 cm    (0.13, 0.27)  -> (6.50, 0.27)
    //   B  +y  291 cm    (6.50, 0.27)  -> (6.50, 3.18)
    //   C  -x  254.5 cm  (6.50, 3.18)  -> (3.955, 3.18)
    //   D  +y  2.03 m    (3.955, 3.18) -> (3.955, 5.21)
    //   E  -x  382.5 cm  (3.955, 5.21) -> (0.13, 5.21)
    //   F  -y  494 cm    (0.13, 5.21)  -> (0.13, 0.27), the first start: the loop closes
    // The decimal sums close the loop exactly, but their binary sums need not: F's typed end is
    // a rounding error from A's start, which wall_typed_join_m makes A's start, copied.
    const std::vector<dvec2> corners = {{0.13, 0.27},  {6.50, 0.27},  {6.50, 3.18},
                                        {3.955, 3.18}, {3.955, 5.21}, {0.13, 5.21}};
    struct Leg {
        std::optional<dvec2> pointer; // where the pointer is moved before typing
        std::string_view typed;
    };
    // A is typed with the pointer still at the start, so along the x axis. For the others the
    // pointer is moved roughly along the wall, about a degree off a right angle to the previous
    // wall, so the direction snaps to it.
    const std::vector<Leg> legs = {
        {std::nullopt, "637"},        {dvec2{6.52, 2.0}, "291"},   {dvec2{5.0, 3.21}, "254.5"},
        {dvec2{3.93, 4.5}, "2.03 m"}, {dvec2{2.0, 5.25}, "382.5"}, {dvec2{0.16, 2.0}, "494"},
    };

    check_nothing_finished(s.send(press_at(corners[0])));
    for (std::size_t i = 0; i < legs.size(); ++i) {
        INFO("wall " << i << ", typed \"" << legs[i].typed << "\"");
        if (legs[i].pointer) {
            check_nothing_finished(s.send(move_to(*legs[i].pointer)));
        }
        const Step step = s.send(typed(legs[i].typed, centimetres));
        CHECK(step.handled);
        CHECK(step.warning.empty());
        REQUIRE(step.transaction.has_value());
        CHECK(*step.transaction == (i + 1 < legs.size() ? "Draw wall" : "Draw wall and room"));
    }

    // Six walls lettered A to F, one undo step each.
    CHECK(s.history.undo_count() == 6);
    const std::vector<doc::Uuid> walls = wall_ids(s.document());
    REQUIRE(walls.size() == 6);
    const std::vector<std::string> labels = {"A", "B", "C", "D", "E", "F"};
    for (std::size_t i = 0; i < 6; ++i) {
        INFO("wall " << labels[i]);
        const doc::Wall& wall = wall_of(s.document(), walls[i]);
        const doc::Wall& next = wall_of(s.document(), walls[(i + 1) % 6]);
        check_wall_entity(entity_of(s.document(), walls[i]), labels[i], corners[i],
                          corners[(i + 1) % 6], issue_corner_m);
        // Meeting ends are equal bit for bit, F's end with A's start too: geom joins only those.
        CHECK(wall.end_m == next.start_m);
    }

    // The room: its outline the walls' starts, bit for bit, already anticlockwise.
    const std::vector<doc::Uuid> rooms = room_ids(s.document());
    REQUIRE(rooms.size() == 1);
    const doc::Entity& room = entity_of(s.document(), rooms[0]);
    CHECK(room.name == "Room");
    REQUIRE(room.room.has_value());
    CHECK(room.room->outline_m == wall_starts(s.document()));
    CHECK(room.room->floor_height_m == 0.0);
    CHECK(room.room->ceiling_height_m == 3.5);
    // 6.37 x 2.91 + 3.825 x 2.03 = 18.5367 + 7.76475 = 26.30145 m^2. With each corner within
    // 0.1 mm, the area is within 0.1 mm x the perimeter, 22.62 m: 2.3e-3 m^2.
    CHECK_THAT(signed_area(room.room->outline_m), WithinAbs(26.30145, 2.3e-3));

    // geom builds every wall, joined at every corner.
    const std::vector<geom::BuiltWall> built = geom::wall_meshes(geom_walls(s.document()));
    REQUIRE(built.size() == 6);
    for (std::size_t i = 0; i < 6; ++i) {
        INFO("wall " << labels[i] << ": " << built[i].problem);
        CHECK(built[i].problem.empty());
        CHECK(built[i].mesh.has_value());
    }
}

// ---- Refusals --------------------------------------------------------------------------------

TEST_CASE("refusals: an end equal to the start is refused with a warning and no transaction, "
          "and the wall is still being drawn",
          "[editor][wall_tool]") {
    Session s;
    check_nothing_finished(s.send(press_at(1.0, 1.0)));
    // 0.36 cm from the start: the grid takes it to the start.
    check_refused(s.send(press_at(1.003, 0.998)));
    CHECK(s.document().entities().empty());
    check_drew_one_wall(s.send(press_at(3.0, 1.0)));
    check_near(newest_wall(s.document()).start_m, {1.0, 1.0}, snapped_m);
}

TEST_CASE("refusals: a typed length that is not greater than 0 is refused with a warning and no "
          "transaction, and the wall is still being drawn",
          "[editor][wall_tool]") {
    Session s;
    check_nothing_finished(s.send(press_at(1.0, 1.0)));
    check_refused(s.send(typed_value(TypedField::length, 0.0)));
    check_refused(s.send(typed_value(TypedField::length, -0.0)));
    check_refused(s.send(typed("-50", centimetres)));
    check_refused(s.send(typed_value(TypedField::length, -1e-12)));
    CHECK(s.document().entities().empty());
    CHECK(s.history.undo_count() == 0);
    check_drew_one_wall(s.send(typed("200", centimetres)));
    check_near(newest_wall(s.document()).start_m, {1.0, 1.0}, snapped_m);
    check_near(newest_wall(s.document()).end_m, {3.0, 1.0}, snapped_m);
}

TEST_CASE("refusals: a wall geom refuses, meeting another at under 2.3 degrees, is not added, and "
          "the warning is geom's problem sentence for it",
          "[editor][wall_tool]") {
    Session s;
    add_wall(s, {0.0, 0.0}, {4.0, 0.0}, "A");
    const doc::Wall a = newest_wall(s.document());
    // The chain starts at wall A's end.
    check_nothing_finished(s.send(press_at(4.0, 0.0)));
    // Back towards (0.5, 0.05) without snapping: 0.82 degrees from wall A at their joint.
    const std::string expected =
        geom_problem_of_new(s.document(), drawn_wall(a.end_m, {0.5, 0.05}));
    REQUIRE_FALSE(expected.empty());
    const Step refused = s.send(press_at(0.5, 0.05, snap_off));
    CHECK(refused.handled);
    CHECK_FALSE(refused.transaction.has_value());
    CHECK(refused.warning == expected);
    CHECK(wall_ids(s.document()).size() == 1);

    // The wall is still being drawn from wall A's end.
    check_drew_one_wall(s.send(press_at(4.0, 3.0)));
    const doc::Wall& b = newest_wall(s.document());
    CHECK(b.start_m == a.end_m);
    CHECK(b.label == "B");
}

TEST_CASE("refusals: a wall whose joint would leave an existing wall unbuildable is not added, and "
          "the warning names that wall with geom's sentence for it",
          "[editor][wall_tool]") {
    Session s;
    // Wall A is 6 cm long: the joint of a wall at about 21 degrees to it reaches past its far end.
    add_wall(s, {0.0, 0.0}, {0.06, 0.0}, "A");
    const doc::Wall a = newest_wall(s.document());
    const doc::Wall added = drawn_wall(a.end_m, {-1.0, 0.4});
    const std::vector<geom::BuiltWall> built =
        geom::wall_meshes(std::vector<geom::Wall>{to_geom(a), to_geom(added)});
    REQUIRE(geom::wall_meshes(std::vector<geom::Wall>{to_geom(a)}).front().problem.empty());
    REQUIRE(built.back().problem.empty());
    REQUIRE_FALSE(built.front().problem.empty());

    check_nothing_finished(s.send(press_at(0.06, 0.0)));
    const Step refused = s.send(press_at(-1.0, 0.4, snap_off));
    CHECK(refused.handled);
    CHECK_FALSE(refused.transaction.has_value());
    CHECK(refused.warning == "Wall A could not be built with this wall: " + built.front().problem);
    CHECK(wall_ids(s.document()).size() == 1);
}

TEST_CASE("refusals: a short wall joined at both ends is judged with both its joints, not only "
          "the one the new wall makes",
          "[editor][wall_tool]") {
    Session s;
    // Wall B is 5 cm long. Wall A meets its start at 20 degrees; a new wall leaving its end at 80
    // degrees cuts its faces from the other end. Either joint alone leaves B a face; both do not.
    const double a_rad = -20.0 * std::numbers::pi / 180.0;
    const double n_rad = 80.0 * std::numbers::pi / 180.0;
    add_wall(s, {-2.0 * std::cos(a_rad), -2.0 * std::sin(a_rad)}, {0.0, 0.0}, "A");
    const doc::Wall a = newest_wall(s.document());
    add_wall(s, {0.0, 0.0}, {0.05, 0.0}, "B");
    const doc::Wall b = newest_wall(s.document());
    const doc::Vec2 far{0.05 + 2.0 * std::cos(n_rad), 2.0 * std::sin(n_rad)};
    const doc::Wall added = drawn_wall(b.end_m, far);
    const auto problems = [](std::vector<doc::Wall> walls) {
        std::vector<geom::Wall> geom_walls;
        for (const doc::Wall& wall : walls) {
            geom_walls.push_back(to_geom(wall));
        }
        std::vector<std::string> sentences;
        for (const geom::BuiltWall& built : geom::wall_meshes(geom_walls)) {
            sentences.push_back(built.problem);
        }
        return sentences;
    };
    REQUIRE(problems({a, b}) == std::vector<std::string>{"", ""});
    REQUIRE(problems({b, added}) == std::vector<std::string>{"", ""});
    const std::vector<std::string> all = problems({a, b, added});
    REQUIRE(all[0].empty());
    REQUIRE_FALSE(all[1].empty());
    REQUIRE(all[2].empty());

    check_nothing_finished(s.send(press_at(0.05, 0.0)));
    const Step refused = s.send(press_at(far.x, far.y, snap_off));
    CHECK(refused.handled);
    CHECK_FALSE(refused.transaction.has_value());
    CHECK(refused.warning == "Wall B could not be built with this wall: " + all[1]);
    CHECK(wall_ids(s.document()).size() == 2);
}

// ---- Escape, Backspace and cancel ------------------------------------------------------------

TEST_CASE("Escape ends the chain and the walls drawn stay; with no chain it is not handled",
          "[editor][wall_tool]") {
    Session s;
    check_not_handled(s.send(key(Key::escape)));

    check_nothing_finished(s.send(press_at(0.0, 0.0)));
    check_drew_one_wall(s.send(press_at(3.0, 0.0)));
    check_nothing_finished(s.send(move_to(3.0, 2.0)));
    REQUIRE_FALSE(s.tool.preview().empty());

    const doc::Document before = s.document();
    const Step escaped = s.send(key(Key::escape));
    check_nothing_finished(escaped);
    CHECK(s.tool.preview().empty());
    CHECK(s.document() == before);
    CHECK(wall_ids(s.document()).size() == 1);
    check_not_handled(s.send(key(Key::escape)));

    // The next press starts a new chain rather than ending a wall.
    check_nothing_finished(s.send(press_at(5.0, 5.0)));
    check_drew_one_wall(s.send(press_at(5.0, 7.0)));
    check_near(newest_wall(s.document()).start_m, {5.0, 5.0}, snapped_m);
}

TEST_CASE("Backspace takes back the last wall of the chain with a Take back wall transaction, and "
          "the wall being drawn starts where that one started",
          "[editor][wall_tool]") {
    Session s;
    check_nothing_finished(s.send(press_at(0.0, 0.0)));
    check_drew_one_wall(s.send(press_at(3.0, 0.0)));
    check_drew_one_wall(s.send(press_at(3.0, 2.0)));
    const std::vector<doc::Uuid> drawn = wall_ids(s.document());
    REQUIRE(drawn.size() == 2);
    const doc::Wall a = wall_of(s.document(), drawn[0]);

    const Step back = s.send(key(Key::backspace));
    CHECK(back.handled);
    REQUIRE(back.transaction.has_value());
    CHECK(*back.transaction == "Take back wall");
    REQUIRE(back.changes.entities.size() == 1);
    CHECK(back.changes.entities[0].entity == drawn[1]);
    CHECK(back.changes.entities[0].kind == doc::ChangeKind::removed);
    CHECK(wall_ids(s.document()) == std::vector<doc::Uuid>{drawn[0]});
    CHECK(s.history.undo_count() == 3);
    CHECK(s.history.undo_name().value_or("") == "Take back wall");

    // The wall being drawn starts at wall A's end again, and takes the freed label B.
    check_drew_one_wall(s.send(press_at(3.0, 2.5)));
    const doc::Wall& again = newest_wall(s.document());
    CHECK(again.start_m == a.end_m);
    CHECK(again.label == "B");

    // Back to wall A's start.
    for (int i = 0; i < 2; ++i) {
        const Step taken = s.send(key(Key::backspace));
        REQUIRE(taken.transaction.has_value());
        CHECK(*taken.transaction == "Take back wall");
    }
    CHECK(s.document().entities().empty());
    check_drew_one_wall(s.send(press_at(0.0, 2.0)));
    CHECK(newest_wall(s.document()).start_m == a.start_m);
    CHECK(newest_wall(s.document()).label == "A");
}

TEST_CASE("Backspace with only a start drops it and ends the chain; with no chain it is not "
          "handled",
          "[editor][wall_tool]") {
    Session s;
    check_not_handled(s.send(key(Key::backspace)));

    check_nothing_finished(s.send(press_at(1.0, 1.0)));
    const Step dropped = s.send(key(Key::backspace));
    check_nothing_finished(dropped);
    CHECK(s.tool.preview().empty());
    check_not_handled(s.send(key(Key::backspace)));
    check_not_handled(s.send(key(Key::escape)));
    // The next press starts a chain rather than ending a wall at it.
    check_nothing_finished(s.send(press_at(3.0, 1.0)));
    CHECK(s.document().entities().empty());
}

TEST_CASE("Backspace when the document no longer has the chain's last wall removes nothing",
          "[editor][wall_tool]") {
    Session s;
    check_nothing_finished(s.send(press_at(0.0, 0.0)));
    check_drew_one_wall(s.send(press_at(3.0, 0.0)));
    s.history.undo();
    REQUIRE(s.document().entities().empty());
    const doc::Document before = s.document();

    // Handled; whatever transaction comes commits without error and changes nothing.
    const Step back = s.send(key(Key::backspace));
    CHECK(back.handled);
    CHECK(back.changes.empty());
    CHECK(s.document() == before);
}

TEST_CASE("cancel abandons the chain without committing anything, as when another tool is chosen",
          "[editor][wall_tool]") {
    Session s;
    // Harmless with nothing in progress.
    s.tool.cancel();
    CHECK(s.tool.preview().empty());

    check_nothing_finished(s.send(press_at(0.0, 0.0)));
    check_drew_one_wall(s.send(press_at(3.0, 0.0)));
    check_nothing_finished(s.send(move_to(3.0, 2.0)));
    REQUIRE_FALSE(s.tool.preview().empty());
    const doc::Document before = s.document();

    s.tool.cancel();
    CHECK(s.tool.preview().empty());
    CHECK(s.tool.guides().empty());
    CHECK(s.document() == before);
    CHECK(s.history.undo_count() == 1);
    check_not_handled(s.send(key(Key::escape)));
    check_not_handled(s.send(key(Key::backspace)));
    check_not_handled(s.send(typed("200", centimetres)));
    // The next press starts a new chain.
    check_nothing_finished(s.send(press_at(3.0, 2.0)));
    CHECK(s.document() == before);
}

// ---- Preview and guides ----------------------------------------------------------------------

TEST_CASE("preview: while a wall is being drawn, the wall as it would be added, under the id, "
          "label and name it is added with; empty at the start and with no chain",
          "[editor][wall_tool]") {
    Session s;
    add_wall(s, {10.0, 10.0}, {12.0, 10.0}, "A");
    add_wall(s, {10.0, 12.0}, {12.0, 12.0}, "B");
    CHECK(s.tool.preview().empty());

    check_nothing_finished(s.send(press_at(1.0, 1.0)));
    // The snapped point is the start: nothing to preview yet.
    CHECK(s.tool.preview().empty());

    // 1.1 degrees from the x axis: (3, 1).
    check_nothing_finished(s.send(move_to(3.0, 1.04)));
    const Preview preview = s.tool.preview();
    REQUIRE(preview.entities.size() == 1);
    const auto& [id, entity] = *preview.entities.begin();
    CHECK_FALSE(id.is_nil());
    CHECK(s.document().find_entity(id) == nullptr);
    check_wall_entity(entity, "C", {1.0, 1.0}, {3.0, 1.0}, snapped_m);

    // The press at the same point adds exactly that entity under that id.
    const Step step = s.send(press_at(3.0, 1.04));
    check_drew_one_wall(step);
    REQUIRE(step.changes.entities.size() == 1);
    CHECK(step.changes.entities[0].entity == id);
    CHECK(entity_of(s.document(), id) == entity);

    // The next wall's preview: a new id, label D, starting at C's end.
    check_nothing_finished(s.send(move_to(3.0, 3.0)));
    const Preview next = s.tool.preview();
    REQUIRE(next.entities.size() == 1);
    const auto& [next_id, next_entity] = *next.entities.begin();
    CHECK(next_id != id);
    CHECK(s.document().find_entity(next_id) == nullptr);
    REQUIRE(next_entity.wall.has_value());
    CHECK(next_entity.wall->start_m == entity.wall->end_m);
    check_wall_entity(next_entity, "D", {3.0, 1.0}, {3.0, 3.0}, snapped_m);
}

TEST_CASE("guides: a direction snap shows a direction guide from the start to the snapped point, "
          "then the length guide, labelled in centimetres",
          "[editor][wall_tool]") {
    Session s;
    check_nothing_finished(s.send(press_at(0.0, 0.0)));
    // 2.86 degrees from the x axis: (2, 0).
    check_nothing_finished(s.send(move_to(2.0, 0.1)));
    const std::vector<Guide> guides = s.tool.guides();
    REQUIRE(guides.size() == 2);
    CHECK(guides[0].kind == GuideKind::direction);
    check_near(guides[0].from_m, {0.0, 0.0, 0.0}, snapped_m);
    check_near(guides[0].to_m, {2.0, 0.0, 0.0}, snapped_m);
    CHECK(guides[1].kind == GuideKind::length);
    check_near(guides[1].from_m, {0.0, 0.0, 0.0}, snapped_m);
    check_near(guides[1].to_m, {2.0, 0.0, 0.0}, snapped_m);
    CHECK(guides[1].label == "200 cm");
}

TEST_CASE("guides: an endpoint snap shows an endpoint guide from the point under the pointer to "
          "the end, then the length guide",
          "[editor][wall_tool]") {
    Session s;
    const doc::Vec2 end{3.0123, 2.0456};
    add_wall(s, end, {3.0123, 4.0}, "A");
    check_nothing_finished(s.send(press_at(0.0, 0.0)));
    // 3.8 cm from the end.
    check_nothing_finished(s.send(move_to(3.05, 2.04)));
    const std::vector<Guide> guides = s.tool.guides();
    REQUIRE(guides.size() == 2);
    CHECK(guides[0].kind == GuideKind::endpoint);
    check_near(guides[0].from_m, {3.05, 2.04, 0.0}, ray_m);
    check_near(guides[0].to_m, {end.x, end.y, 0.0}, ray_m);
    CHECK(guides[1].kind == GuideKind::length);
    check_near(guides[1].from_m, {0.0, 0.0, 0.0}, ray_m);
    check_near(guides[1].to_m, {end.x, end.y, 0.0}, ray_m);
    // sqrt(3.0123^2 + 2.0456^2) = 3.641213 m: 364.1 cm to the nearest millimetre.
    CHECK(guides[1].label == "364.1 cm");
}

TEST_CASE("guides: a grid point shows only the length guide, labelled with format_length",
          "[editor][wall_tool]") {
    Session s;
    check_nothing_finished(s.send(press_at(0.0, 0.0)));
    check_nothing_finished(s.send(move_to(1.234, 2.346)));
    const std::vector<Guide> guides = s.tool.guides();
    REQUIRE(guides.size() == 1);
    CHECK(guides[0].kind == GuideKind::length);
    check_near(guides[0].to_m, {1.23, 2.35, 0.0}, snapped_m);
    // sqrt(1.23^2 + 2.35^2) = sqrt(7.0354) = 2.652433 m: 265.2 cm.
    CHECK(guides[0].label == "265.2 cm");
    CHECK(guides[0].label == format_length(std::hypot(1.23, 2.35), centimetres));
}

TEST_CASE("guides: in an inches project the length guide is labelled in inches",
          "[editor][wall_tool]") {
    Session s(document_in(inches));
    check_nothing_finished(s.send(press_at(0.0, 0.0)));
    check_nothing_finished(s.send(move_to(3.0, 0.0)));
    const std::vector<Guide> guides = s.tool.guides();
    REQUIRE_FALSE(guides.empty());
    CHECK(guides.back().kind == GuideKind::length);
    // 3 m / 0.0254 m = 118.1102 in: 118.11 in to the nearest hundredth.
    CHECK(guides.back().label == "118.11 in");
}

// ---- Events the tool does not use ------------------------------------------------------------

TEST_CASE("events the tool does not use are not handled, so the viewport gives them to the "
          "camera: rays that miss the floor, other buttons, releases, u= and h=",
          "[editor][wall_tool]") {
    Session s;

    // Rays that do not meet the floor from above, or meet it at a point that is not finite.
    struct Ray {
        dvec3 origin;
        dvec3 direction;
    };
    const std::vector<Ray> misses = {
        {{1.0, 1.0, 1.6}, {0.0, 1.0, 0.5}},           // up at the ceiling
        {{1.0, 1.0, 1.6}, {1.0, 0.0, 0.0}},           // level
        {{1.0, 1.0, -0.5}, {0.0, 0.0, 1.0}},          // from below, up through the floor
        {{1.0, 1.0, -0.5}, {0.0, 0.0, -1.0}},         // below the floor, looking down
        {{not_a_number, 1.0, 1.6}, {0.0, 0.0, -1.0}}, // not a number
        {{inf, 1.0, 1.6}, {0.0, 0.0, -1.0}},          // infinitely far
        {{1.0, 1.0, 1.6}, {1e300, 0.0, -1e-300}},     // meets the floor beyond any double
        {{1.0, 1.0, 1.6}, {0.0, 0.0, not_a_number}},  // no direction
    };
    const auto check_misses = [&](PointerAction action) {
        for (const Ray& ray : misses) {
            INFO("ray from (" << ray.origin.x << ", " << ray.origin.y << ", " << ray.origin.z
                              << ") along (" << ray.direction.x << ", " << ray.direction.y << ", "
                              << ray.direction.z << ")");
            check_not_handled(s.send(PointerEvent{.action = action,
                                                  .button = action == PointerAction::press
                                                                ? PointerButton::primary
                                                                : PointerButton::none,
                                                  .ray_origin_m = ray.origin,
                                                  .ray_direction = ray.direction,
                                                  .modifiers = {}}));
        }
    };

    SECTION("with no chain") {
        check_not_handled(s.send(move_to(1.0, 1.0)));
        check_not_handled(
            s.send(down_onto(PointerAction::press, PointerButton::secondary, 1.0, 1.0)));
        check_not_handled(s.send(down_onto(PointerAction::press, PointerButton::middle, 1.0, 1.0)));
        check_not_handled(
            s.send(down_onto(PointerAction::release, PointerButton::primary, 1.0, 1.0)));
        check_not_handled(s.send(typed("425", centimetres)));
        check_not_handled(s.send(typed("u=2.35 m", centimetres)));
        check_not_handled(s.send(key(Key::escape)));
        check_not_handled(s.send(key(Key::backspace)));
        check_misses(PointerAction::press);
        CHECK(s.tool.preview().empty());
        CHECK(s.document().entities().empty());
    }

    SECTION("with a chain in progress, which goes on") {
        check_nothing_finished(s.send(press_at(1.0, 1.0)));
        check_not_handled(
            s.send(down_onto(PointerAction::press, PointerButton::secondary, 3.0, 1.0)));
        check_not_handled(s.send(down_onto(PointerAction::press, PointerButton::middle, 3.0, 1.0)));
        check_not_handled(
            s.send(down_onto(PointerAction::release, PointerButton::primary, 3.0, 1.0)));
        check_not_handled(
            s.send(down_onto(PointerAction::release, PointerButton::secondary, 3.0, 1.0)));
        check_not_handled(s.send(typed("u=2.35 m", centimetres)));
        check_not_handled(s.send(typed("h=160", centimetres)));
        check_not_handled(s.send(typed_value(TypedField::u, 1.0)));
        check_not_handled(s.send(typed_value(TypedField::h, 1.0)));
        check_misses(PointerAction::press);
        check_misses(PointerAction::move);
        CHECK(s.document().entities().empty());

        // The chain is still there: the next press ends a wall from (1, 1).
        check_drew_one_wall(s.send(press_at(3.0, 1.0)));
        check_near(newest_wall(s.document()).start_m, {1.0, 1.0}, snapped_m);
    }
}

TEST_CASE("pointer: a slanted ray from above stands for the point where it meets the floor, and "
          "a ray from the floor's own height for its origin",
          "[editor][wall_tool]") {
    Session s;
    // From (1, 1, 2) along (0.5, 0.25, -1): the floor at t = 2, (2, 1.5).
    check_nothing_finished(s.send(PointerEvent{.action = PointerAction::press,
                                               .button = PointerButton::primary,
                                               .ray_origin_m = {1.0, 1.0, 2.0},
                                               .ray_direction = {0.5, 0.25, -1.0},
                                               .modifiers = {}}));
    // From (4, 3.5, 0) straight down: its origin, on the floor (ray_origin_m.z >= 0).
    check_drew_one_wall(s.send(PointerEvent{.action = PointerAction::press,
                                            .button = PointerButton::primary,
                                            .ray_origin_m = {4.0, 3.5, 0.0},
                                            .ray_direction = {0.0, 0.0, -2.0},
                                            .modifiers = {}}));
    const doc::Wall& drawn = newest_wall(s.document());
    check_near(drawn.start_m, {2.0, 1.5}, snapped_m);
    check_near(drawn.end_m, {4.0, 3.5}, snapped_m);
}

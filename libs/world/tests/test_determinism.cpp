// SPDX-License-Identifier: Apache-2.0

// The same document always compiles to the same world (#61): equal worlds from two compiles, in a
// fixed order by entity id; images named by asset hash and extension, never loaded; and the world's
// ids, which trace every result back to the document's entities. And equality itself (#139): a
// change to any one value of a mesh, a painting's material or a spot makes two worlds unequal.

#include "world_checks.hpp"

#include <cs/doc/components.hpp>
#include <cs/doc/document.hpp>
#include <cs/doc/project_io.hpp>
#include <cs/doc/work.hpp>
#include <cs/geom/mesh.hpp>
#include <cs/light/distribution.hpp>
#include <cs/light/luminaire.hpp>
#include <cs/material/painting_material.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace cs::world;
using namespace cs::world::test;

namespace doc = cs::doc;

namespace {

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// Ids that sort before every id of the skeleton: byte 5 is 0xdb, the skeleton's 0xdc.
constexpr std::string_view early_exhibit_text = "01a1cd0d-dbff-7000-8000-000000000001";
constexpr std::string_view early_spot_text = "01a1cd0d-dbff-7000-8000-000000000002";
constexpr std::string_view early_viewpoint_text = "01a1cd0d-dbff-7000-8000-000000000003";
constexpr std::string_view early_work_text = "01a1cd0d-dbff-7000-8000-000000000004";

// The skeleton plus an unframed work on wall C, a second spot on the track and a second
// viewpoint, each with an id that sorts before the room's, so that a world listing entities by
// kind (rooms first) would be out of order.
doc::Document with_early_entities() {
    auto data = skeleton_data();

    doc::Work second_work = work(data, chart_work_text);
    second_work.number = "2";
    second_work.title = "Second";
    second_work.image.reset();
    data.works.emplace(uuid(early_work_text), second_work);

    doc::Entity exhibit;
    exhibit.name = "Second";
    exhibit.exhibit = doc::Exhibit{.work = uuid(early_work_text)};
    exhibit.placement = doc::OnWall{.wall = uuid(wall_c_text),
                                    .face = doc::WallFace::a,
                                    .distance_m = 3.0,
                                    .centre_height_m = 1.5,
                                    .stand_off_m = 0.04};
    data.entities.emplace(uuid(early_exhibit_text), exhibit);

    doc::Entity spot;
    spot.name = "Spot 0";
    spot.placement = doc::OnTrack{.track = uuid(track_text), .distance_m = 0.5};
    spot.luminaire = doc::Luminaire{.fixture_type = "generic-spot-800",
                                    .dimming = 1.0,
                                    .aim = doc::AimAtPoint{.point_m = {1.5, 0.0, 1.5}},
                                    .colour_temperature_k = std::nullopt};
    data.entities.emplace(uuid(early_spot_text), spot);

    doc::Entity viewpoint;
    viewpoint.name = "From the corner";
    viewpoint.viewpoint = doc::Viewpoint{.position_m = {1.0, 1.0, 1.6},
                                         .yaw_rad = 0.0,
                                         .pitch_rad = 0.0,
                                         .field_of_view_rad = 50.0 * degrees,
                                         .ev100 = std::nullopt};
    data.entities.emplace(uuid(early_viewpoint_text), viewpoint);

    return accepted(data);
}

} // namespace

TEST_CASE("determinism: compiling the skeleton twice gives equal worlds", "[world]") {
    const doc::Document document = skeleton();
    const World first = compile(document);
    const World second = compile(document);
    CHECK(first == second);

    // And from a second load of the same folder.
    CHECK(compile(skeleton()) == first);
}

TEST_CASE("determinism: compiling a larger document twice gives equal worlds", "[world]") {
    const doc::Document document = with_early_entities();
    CHECK(compile(document) == compile(document));
}

TEST_CASE("determinism: worlds from different documents are not equal", "[world]") {
    // operator== looks at the values, not only the counts: each change below keeps every count.
    const World skeleton_world = compile(skeleton());
    auto data = skeleton_data();
    SECTION("a dimmed spot") {
        entity(data, spot_text).luminaire->dimming = 0.5;
    }
    SECTION("a spot aimed elsewhere") {
        entity(data, spot_text).luminaire->aim =
            doc::AimAtPoint{.point_m = {.x = 3.0, .y = 0.0, .z = 1.0}};
    }
    SECTION("a warmer spot") {
        entity(data, spot_text).luminaire->colour_temperature_k = 2700.0;
    }
    SECTION("a work hung higher") {
        std::get<doc::OnWall>(*entity(data, chart_text).placement).centre_height_m = 1.6;
    }
    SECTION("another image") {
        work(data, chart_work_text).image->sha256 = std::string(64, 'a');
    }
    SECTION("another exposure") {
        entity(data, viewpoint_text).viewpoint->ev100 = 9.0;
    }
    SECTION("another frame colour") {
        entity(data, chart_text).framing->colour = doc::LinearRgb{.r = 0.5, .g = 0.5, .b = 0.5};
    }
    CHECK_FALSE(compile(accepted(data)) == skeleton_world);
}

TEST_CASE("ordering: instances, exhibits, lights and cameras are ordered by entity id", "[world]") {
    const World world = compile(with_early_entities());
    check_well_formed(world);
    CHECK(world.problems.empty());

    // Instances by entity id, and within an entity by part (world.hpp: room, wall, painting,
    // frame): the early work's painting; the gallery's floor and ceiling; walls A to D, two each;
    // the chart's painting and frame.
    const std::vector<Id> instance_entities = {
        id(early_exhibit_text), id(gallery_text), id(gallery_text), id(wall_a_text),
        id(wall_a_text),        id(wall_b_text),  id(wall_b_text),  id(wall_c_text),
        id(wall_c_text),        id(wall_d_text),  id(wall_d_text),  id(chart_text),
        id(chart_text)};
    const std::vector<Part> instance_parts = {
        Part::painting, Part::room, Part::room, Part::wall, Part::wall,     Part::wall, Part::wall,
        Part::wall,     Part::wall, Part::wall, Part::wall, Part::painting, Part::frame};
    REQUIRE(world.instances.size() == instance_entities.size());
    for (std::size_t i = 0; i < world.instances.size(); ++i) {
        INFO("instance " << i);
        CHECK(world.instances[i].entity == instance_entities[i]);
        CHECK(world.instances[i].part == instance_parts[i]);
    }

    REQUIRE(world.exhibits.size() == 2);
    CHECK(world.exhibits[0].entity == id(early_exhibit_text));
    CHECK(world.exhibits[0].work == id(early_work_text));
    CHECK(world.exhibits[1].entity == id(chart_text));

    REQUIRE(world.lights.size() == 2);
    CHECK(world.lights[0].entity == id(early_spot_text));
    CHECK(world.lights[1].entity == id(spot_text));

    REQUIRE(world.cameras.size() == 2);
    CHECK(world.cameras[0].entity == std::optional<Id>(id(early_viewpoint_text)));
    CHECK(world.cameras[1].entity == std::optional<Id>(id(viewpoint_text)));
}

TEST_CASE("ordering: the skeleton's instances run room, walls, painting, frame", "[world]") {
    // The room's id (...02) sorts before the walls' (...03 to ...06) and the chart's (...07); the
    // room's floor before its ceiling, each wall's face A before its face B, and the chart's
    // painting before its frame.
    const World world = compile(skeleton());
    REQUIRE(world.instances.size() == 12);
    CHECK(world.instances[0].part == Part::room);
    CHECK(world.instances[1].part == Part::room);
    for (std::size_t i = 2; i < 10; ++i) {
        INFO("instance " << i);
        CHECK(world.instances[i].part == Part::wall);
    }
    CHECK(world.instances[2].entity == id(wall_a_text));
    CHECK(world.instances[9].entity == id(wall_d_text));
    CHECK(world.instances[10].part == Part::painting);
    CHECK(world.instances[11].part == Part::frame);
}

TEST_CASE("images: the world names images by asset hash and extension and loads none", "[world]") {
    SECTION("an asset that is not on disk compiles to the same reference") {
        // No file anywhere is named by this hash, so the world cannot have read one.
        const std::string hash(64, '0');
        auto data = skeleton_data();
        work(data, chart_work_text).image = doc::AssetRef{.sha256 = hash, .extension = "exr"};
        const World world = compile(accepted(data));
        check_well_formed(world);
        CHECK(world.problems.empty());

        const Instance& painting = the_instance(world, id(chart_text), Part::painting);
        const auto* surface = std::get_if<PaintingSurface>(&material_of(world, painting));
        REQUIRE(surface != nullptr);
        REQUIRE(surface->image.has_value());
        CHECK(*surface->image == AssetRef{.sha256 = hash, .extension = "exr"});
    }

    SECTION("a document read from text, with no folder of assets, compiles to the same world") {
        const doc::Document from_text =
            doc::parse_project_json(read_file(skeleton_folder() / "project.json"));
        CHECK(compile(from_text) == compile(skeleton()));
    }
}

TEST_CASE("ids: Id::to_string gives the entity's canonical lowercase UUID text", "[world]") {
    SECTION("from the bytes of a document id") {
        for (const auto text : {chart_work_text, gallery_text, chart_text, viewpoint_text}) {
            CHECK(id(text).to_string() == text);
            CHECK(id(text).to_string() == uuid(text).to_string());
        }
    }
    SECTION("nil") {
        CHECK(Id{}.to_string() == "00000000-0000-0000-0000-000000000000");
    }
    SECTION("every hexadecimal digit, in lowercase") {
        const Id::Bytes bytes = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef,
                                 0xfe, 0xdc, 0xba, 0x98, 0x76, 0x54, 0x32, 0x10};
        CHECK(Id(bytes).to_string() == "01234567-89ab-cdef-fedc-ba9876543210");
    }
    SECTION("all ones") {
        Id::Bytes bytes{};
        bytes.fill(0xff);
        CHECK(Id(bytes).to_string() == "ffffffff-ffff-ffff-ffff-ffffffffffff");
    }
}

TEST_CASE("ids: the world's ids are the document's, in the document's order", "[world]") {
    const World world = compile(skeleton());
    REQUIRE(world.exhibits.size() == 1);
    CHECK(world.exhibits.front().entity.to_string() == chart_text);
    CHECK(world.exhibits.front().work.to_string() == chart_work_text);
    REQUIRE(world.lights.size() == 1);
    CHECK(world.lights.front().entity.to_string() == spot_text);
    REQUIRE(world.cameras.size() == 1);
    REQUIRE(world.cameras.front().entity.has_value());
    CHECK(world.cameras.front().entity->to_string() == viewpoint_text);

    // Byte by byte, as the document orders its ids.
    CHECK(id(gallery_text) < id(chart_text));
    CHECK(id("01a1cd0d-dbff-7000-8000-000000000001") < id(gallery_text));
}

namespace {

// The skeleton's world with its one light rebuilt around a spot of these values, made afresh:
// two calls with equal values give lights that share nothing but equal values.
World with_spot(const World& world, double lumens, double beam_angle_rad, double field_angle_rad) {
    World copy = world;
    REQUIRE(copy.lights.size() == 1);
    Light& light = copy.lights.front();
    const glm::dvec3 position_m = light.luminaire.position_m();
    const glm::dvec3 aim_point_m = position_m + light.luminaire.axis();
    auto spot =
        std::make_shared<const cs::light::GenericSpot>(lumens, beam_angle_rad, field_angle_rad);
    light.luminaire = cs::light::Luminaire(position_m, aim_point_m, spot);
    light.spot = spot;
    return copy;
}

// Found first and then required, rather than a FAIL after the loop: MSVC knows FAIL throws and
// rejects the code after it as unreachable (C4702), and GCC wants a return or a throw there.
cs::material::PaintingMaterial& painting_parameters(World& world) {
    cs::material::PaintingMaterial* found = nullptr;
    for (Material& material : world.materials) {
        if (auto* surface = std::get_if<PaintingSurface>(&material)) {
            found = &surface->parameters;
            break;
        }
    }
    INFO("the world has no painting surface");
    REQUIRE(found != nullptr);
    return *found;
}

} // namespace

TEST_CASE("equality: changing any value of a mesh makes worlds unequal", "[world]") {
    const World original = compile(skeleton());
    REQUIRE_FALSE(original.meshes.empty());
    REQUIRE_FALSE(original.meshes.front().positions.empty());
    World changed = original;
    cs::geom::Mesh& mesh = changed.meshes.front();
    SECTION("a position") {
        mesh.positions.back().z += 1e-6;
    }
    SECTION("a normal") {
        mesh.normals.back() = -mesh.normals.back();
    }
    SECTION("a uv") {
        mesh.uvs.back().x += 1e-6;
    }
    SECTION("an index") {
        std::swap(mesh.indices[0], mesh.indices[1]);
    }
    CHECK_FALSE(changed == original);
    CHECK(changed != original);
}

TEST_CASE("equality: changing any parameter of a painting's material makes worlds unequal",
          "[world]") {
    const World original = compile(skeleton());
    World changed = original;
    cs::material::PaintingMaterial& p = painting_parameters(changed);
    SECTION("base colour") {
        p.base.color.g += 0.01;
    }
    SECTION("base roughness") {
        p.base.roughness += 0.01;
    }
    SECTION("base specular weight") {
        p.base.specular_weight = 0.0;
    }
    SECTION("coat weight") {
        p.coat.weight = 1.0;
    }
    SECTION("coat roughness") {
        p.coat.roughness += 0.01;
    }
    SECTION("coat ior") {
        p.coat.ior = 1.5;
    }
    SECTION("metal weight") {
        p.metal.weight = 1.0;
    }
    SECTION("metal f0") {
        p.metal.f0.b += 0.01;
    }
    SECTION("metal edge tint") {
        p.metal.edge_tint.r -= 0.01;
    }
    SECTION("metal roughness") {
        p.metal.roughness = 0.29;
    }
    SECTION("fuzz weight") {
        p.fuzz.weight = 1.0;
    }
    SECTION("fuzz colour") {
        p.fuzz.color.r = 0.5;
    }
    SECTION("fuzz roughness") {
        p.fuzz.roughness += 0.01;
    }
    SECTION("glazing present") {
        p.glazing.present = !p.glazing.present;
    }
    SECTION("glazing ior") {
        p.glazing.ior = 1.5;
    }
    SECTION("glazing reflectance scale") {
        p.glazing.reflectance_scale = 0.12;
    }
    SECTION("glazing transmittance") {
        p.glazing.transmittance.g += 0.01;
    }
    CHECK_FALSE(changed == original);
}

TEST_CASE("equality: lights compare their spots by value, not by address", "[world]") {
    const World original = compile(skeleton());
    REQUIRE(original.lights.size() == 1);
    const auto& spot = *original.lights.front().spot;
    const double lumens = spot.total_lumens();
    const double beam_rad = spot.beam_angle_rad();
    const double field_rad = spot.field_angle_rad();

    const World reference = with_spot(original, lumens, beam_rad, field_rad);
    REQUIRE(reference.lights.front().spot != original.lights.front().spot);

    SECTION("equal values in separate objects are equal") {
        CHECK(with_spot(original, lumens, beam_rad, field_rad) == reference);
    }
    SECTION("other lumens") {
        CHECK_FALSE(with_spot(original, lumens * 0.5, beam_rad, field_rad) == reference);
    }
    SECTION("another beam angle") {
        CHECK_FALSE(with_spot(original, lumens, beam_rad * 0.9, field_rad) == reference);
    }
    SECTION("another field angle") {
        CHECK_FALSE(with_spot(original, lumens, beam_rad, field_rad * 1.1) == reference);
    }
}

TEST_CASE("equality: changing any member of a light makes worlds unequal", "[world]") {
    // Light::operator== is written out (world.hpp), so each member has a section of its own, and
    // the spot and the luminaire's distribution, which compile makes the same object, are changed
    // one at a time so that neither comparison hides the other.
    const World original = compile(skeleton());
    REQUIRE(original.lights.size() == 1);
    const auto& spot = *original.lights.front().spot;
    const World reference =
        with_spot(original, spot.total_lumens(), spot.beam_angle_rad(), spot.field_angle_rad());
    World changed = reference;
    Light& light = changed.lights.front();
    const glm::dvec3 position_m = light.luminaire.position_m();
    const glm::dvec3 aim_point_m = position_m + light.luminaire.axis();
    const auto other_spot = std::make_shared<const cs::light::GenericSpot>(
        spot.total_lumens() * 0.5, spot.beam_angle_rad(), spot.field_angle_rad());

    SECTION("the entity") {
        light.entity = id(early_spot_text);
    }
    SECTION("the colour temperature") {
        light.colour_temperature_k += 1.0;
    }
    SECTION("the luminaire's position") {
        light.luminaire =
            cs::light::Luminaire(position_m + glm::dvec3{0.0, 0.0, -0.01}, aim_point_m, light.spot);
    }
    SECTION("the luminaire's aim") {
        light.luminaire =
            cs::light::Luminaire(position_m, aim_point_m + glm::dvec3{0.1, 0.0, 0.0}, light.spot);
    }
    SECTION("only the spot") {
        light.spot = other_spot;
    }
    SECTION("only the luminaire's distribution") {
        light.luminaire = cs::light::Luminaire(position_m, aim_point_m, other_spot);
    }
    CHECK_FALSE(changed == reference);
}

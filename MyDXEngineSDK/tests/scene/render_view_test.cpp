#include "scene_test_utils.h"
#include "render_pass/render_view.h"
#include "scene/camera.h"
#include "render_pass/tone_map_pass.h"

#include <limits>
#include <stdexcept>

using namespace Skyline;

TEST_CASE("Environment conversion maps Y-up world axes into Z-up space", "[scene][render-view]")
{
    const Matrix conversion = environmentFromYUpWorld();
    Vector3 right(1, 0, 0), up(0, 1, 0), forward(0, 0, 1);
    conversion.Apply(right);
    conversion.Apply(up);
    conversion.Apply(forward);
    CHECK_VEC3(right, 1, 0, 0);
    CHECK_VEC3(up, 0, 0, 1);
    CHECK_VEC3(forward, 0, -1, 0);
}

TEST_CASE("Environment view preserves translated rotated camera rays without transposition", "[scene][render-view]")
{
    Camera camera;
    camera.transform.position = Vector3(3, 5, -7);
    camera.transform.rotation = SceneTest::RotationY(0.63f);
    RenderView view;
    view.view = camera.ViewMatrix();
    view.projection = camera.ProjectionMatrix();
    view.position = camera.transform.position;

    SECTION("world already uses Z-up") {}
    SECTION("world uses Y-up") { view.worldToEnvironment = environmentFromYUpWorld(); }

    const auto environment = makeEnvironmentView(view);
    Vector3 expectedPosition = view.position;
    view.worldToEnvironment.Apply(expectedPosition);
    CHECK_VEC3(environment.cameraPosition, expectedPosition.x, expectedPosition.y, expectedPosition.z);

    // 以獨立的 DirectXMath 乘法順序驗證相機平移、旋轉與非中央視線。
    const auto expectedInverseView = DirectX::XMMatrixMultiply(
        DirectX::XMMatrixInverse(nullptr, static_cast<DirectX::XMMATRIX>(view.view)),
        static_cast<DirectX::XMMATRIX>(view.worldToEnvironment));
    DirectX::XMFLOAT3 expected{};
    DirectX::XMStoreFloat3(&expected, DirectX::XMVector3TransformCoord(
        DirectX::XMVectorSet(0.4f, -0.2f, 1.0f, 1.0f), expectedInverseView));
    Vector3 actual(0.4f, -0.2f, 1.0f);
    environment.inverseView.Apply(actual);
    CHECK_VEC3(actual, expected.x, expected.y, expected.z);

    const Matrix identity = view.projection * environment.inverseProjection;
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column)
            CHECK(identity.mat.m[row][column] == Catch::Approx(row == column ? 1.0f : 0.0f).margin(1e-4f));
}

TEST_CASE("Tone mapping rejects invalid settings before initialization without changing state", "[scene][tone-map]")
{
    const ToneMapSettings valid{ToneMapOperator::Reinhard, 1.75f, true, 2.4f};
    ToneMapPass pass(valid);
    auto invalid = valid;
    SECTION("unknown operator") { invalid.toneOperator = static_cast<ToneMapOperator>(99); }
    SECTION("zero exposure") { invalid.exposure = 0; }
    SECTION("negative exposure") { invalid.exposure = -1; }
    SECTION("infinite exposure") { invalid.exposure = std::numeric_limits<float>::infinity(); }
    SECTION("NaN exposure") { invalid.exposure = std::numeric_limits<float>::quiet_NaN(); }
    SECTION("zero gamma") { invalid.gamma = 0; }
    SECTION("negative gamma") { invalid.gamma = -1; }
    SECTION("infinite gamma") { invalid.gamma = std::numeric_limits<float>::infinity(); }
    SECTION("NaN gamma") { invalid.gamma = std::numeric_limits<float>::quiet_NaN(); }
    REQUIRE_THROWS_AS(ToneMapPass(invalid), std::invalid_argument);
    REQUIRE_THROWS_AS(pass.setSettings(invalid), std::invalid_argument);
    const auto& retained = pass.getSettings();
    CHECK(retained.toneOperator == valid.toneOperator);
    CHECK(retained.exposure == valid.exposure);
    CHECK(retained.applyGamma == valid.applyGamma);
    CHECK(retained.gamma == valid.gamma);
}

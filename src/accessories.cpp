// Accessories of the Garage and small objects of the kill effects: shared by every car, looks only.
// Origin where the object touches the car: +Y up, +Z towards the front of the car. Metres
#include "mesh_builder.h"
#include "vehicle_build.h"

namespace game {
namespace {

using Builder = LowPolyBuilder;

Model Finish(Builder& b, float crease = 40.0f) { b.SmoothNormals(crease); return b.BuildModel(); }

void Ball(Builder& b, Vector3 c, Vector3 r, int segs = 14, int rings = 9) {
    auto at = [&](int i, int j) {
        const float p = PI * (static_cast<float>(j) / static_cast<float>(rings) - 0.5f), a = 2.0f * PI * static_cast<float>(i) / static_cast<float>(segs);
        return Vector3{ c.x + r.x * std::cos(p) * std::cos(a), c.y + r.y * std::sin(p), c.z + r.z * std::cos(p) * std::sin(a) };
    };
    for (int j = 0; j < rings; ++j) for (int i = 0; i < segs; ++i) {
        const Vector3 p0 = at(i, j), p1 = at(i + 1, j), p2 = at(i + 1, j + 1), p3 = at(i, j + 1);
        const Vector3 out = Vector3Subtract(Vector3Scale(Vector3Add(Vector3Add(p0, p1), Vector3Add(p2, p3)), 0.25f), c);
        if (j > 0)         b.AddTriOutward(p0, p1, p2, out);
        if (j < rings - 1) b.AddTriOutward(p0, p2, p3, out);
    }
}

// Thick line through some points, each one with its radius
void Bent(Builder& b, const std::vector<Vector4>& p, int sides = 10) {
    for (size_t i = 0; i + 1 < p.size(); ++i) b.AddTube({ p[i].x, p[i].y, p[i].z }, { p[i + 1].x, p[i + 1].y, p[i + 1].z }, p[i].w, p[i + 1].w, sides, i == 0, i + 2 == p.size());
}

// Solid of revolution standing on Y: list of (y, radius)
void Turned(Builder& b, float x, float z, const std::vector<Vector2>& prof, int sides = 18) {
    for (size_t i = 0; i + 1 < prof.size(); ++i) b.AddTube({ x, prof[i].x, z }, { x, prof[i + 1].x, z }, prof[i].y, prof[i + 1].y, sides, i == 0, i + 2 == prof.size());
}

void Ring(Builder& b, Vector3 c, float big, float small, int segs = 22) { // Lying flat
    for (int i = 0; i < segs; ++i) {
        const float a0 = 2.0f * PI * static_cast<float>(i) / static_cast<float>(segs), a1 = 2.0f * PI * static_cast<float>(i + 1) / static_cast<float>(segs);
        for (int j = 0; j < 10; ++j) {
            const float q0 = 2.0f * PI * static_cast<float>(j) / 10.0f, q1 = 2.0f * PI * static_cast<float>(j + 1) / 10.0f;
            auto at = [&](float a, float q) { const float r = big + small * std::cos(q); return Vector3{ c.x + r * std::cos(a), c.y + small * std::sin(q), c.z + r * std::sin(a) }; };
            const float am = 0.5f * (a0 + a1), qm = 0.5f * (q0 + q1);
            b.AddQuadOutward(at(a0, q0), at(a1, q0), at(a1, q1), at(a0, q1), { std::cos(qm) * std::cos(am), std::sin(qm), std::cos(qm) * std::sin(am) });
        }
    }
}

constexpr Color kWhite{ 226, 226, 222, 255 }, kBlack{ 22, 22, 26, 255 }, kYellow{ 236, 188, 34, 255 }, kOrange{ 226, 112, 26, 255 }, kPink{ 232, 110, 156, 255 }, kGold{ 222, 164, 44, 255 },
                kSteel{ 150, 156, 166, 255 }, kRed{ 200, 34, 36, 255 }, kPlastic{ 60, 64, 74, 255 };

void Eyes(Builder& b, float x, float y, float z, float r) {
    for (float s : { 1.0f, -1.0f }) {
        b.SetColor(kWhite); Ball(b, { s * x, y, z }, { r, r, r }, 10, 6);
        b.SetColor(kBlack); Ball(b, { s * x * 1.12f, y, z + r * 0.62f }, { r * 0.55f, r * 0.6f, r * 0.55f }, 8, 6);
    }
}

} // namespace

void BuildAccessoryModels(WeaponModelSet& out) {
    auto put = [&](CarAccessory a, Builder& b, float crease = 40.0f) { out.accessory[static_cast<size_t>(a)] = Finish(b, crease); };

    { // Rubber duck
        Builder b;
        b.SetColor(kYellow);
        Ball(b, { 0.0f, 0.16f, -0.02f }, { 0.20f, 0.16f, 0.26f }, 18, 11);
        Bent(b, { { 0, 0.20f, -0.20f, 0.12f }, { 0, 0.30f, -0.31f, 0.02f } }, 10);
        Ball(b, { 0.0f, 0.41f, 0.12f }, { 0.145f, 0.145f, 0.145f }, 16, 11);
        for (float s : { 1.0f, -1.0f }) Ball(b, { s * 0.18f, 0.20f, -0.05f }, { 0.05f, 0.08f, 0.15f }, 10, 7);
        b.SetColor(kOrange);
        Ball(b, { 0.0f, 0.385f, 0.27f }, { 0.080f, 0.026f, 0.085f }, 12, 6);
        Eyes(b, 0.075f, 0.455f, 0.225f, 0.030f);
        put(CarAccessory::Duck, b);
    }
    { // Unicorn horn: a cone and its golden thread
        Builder b;
        const Vector3 top{ 0.0f, 0.70f, 0.42f };
        b.SetColor(kWhite);
        b.AddTube({ 0, -0.02f, 0 }, top, 0.105f, 0.008f, 18, true, true);
        b.SetColor(kGold);
        b.AddTube({ 0, -0.02f, 0 }, { 0, 0.035f, 0.02f }, 0.150f, 0.120f, 18, true, true);
        const Vector3 axis = Vector3Normalize(top), side{ 1, 0, 0 }, other = Vector3CrossProduct(axis, side);
        Vector3 last{};
        for (int i = 0; i <= 70; ++i) {
            const float u = static_cast<float>(i) / 70.0f, a = u * 2.0f * PI * 5.0f, r = 0.105f * (1.0f - u) + 0.008f;
            const Vector3 p = Vector3Add(Vector3Scale(top, u), Vector3Add(Vector3Scale(side, r * std::cos(a)), Vector3Scale(other, r * std::sin(a))));
            if (i > 0) b.AddTube(last, p, 0.017f * (1.0f - 0.6f * u), 0.017f * (1.0f - 0.6f * u), 6);
            last = p;
        }
        put(CarAccessory::UnicornHorn, b);
    }
    { // Moustache with curled ends
        Builder b;
        b.SetColor({ 58, 34, 20, 255 });
        for (float s : { 1.0f, -1.0f })
            Bent(b, { { 0, 0.02f, 0.02f, 0.045f }, { s * 0.12f, 0.00f, 0.05f, 0.095f }, { s * 0.27f, -0.06f, 0.05f, 0.090f }, { s * 0.43f, -0.07f, 0.03f, 0.062f }, { s * 0.55f, 0.00f, 0.02f, 0.042f },
                      { s * 0.61f, 0.10f, 0.02f, 0.030f }, { s * 0.57f, 0.18f, 0.02f, 0.022f }, { s * 0.50f, 0.18f, 0.02f, 0.012f } }, 12);
        put(CarAccessory::Moustache, b, 60.0f);
    }
    { // A pan at the end of its string, towards the back
        Builder b;
        b.SetColor({ 170, 150, 110, 255 });
        b.AddTube({ 0, 0, 0 }, { 0, 0, -0.78f }, 0.009f, 0.009f, 6);
        b.SetColor(kSteel);
        b.AddTube({ 0, 0, -0.78f }, { 0, 0, -0.84f }, 0.13f, 0.14f, 18, true, false);
        b.AddTube({ 0, 0, -0.84f }, { 0, 0, -1.00f }, 0.14f, 0.15f, 18, false, false);
        b.AddTube({ 0, 0, -1.00f }, { 0, 0, -1.02f }, 0.165f, 0.165f, 18, true, false);
        b.SetColor({ 74, 78, 86, 255 });
        b.AddTube({ 0, 0, -1.01f }, { 0, 0, -1.012f }, 0.145f, 0.145f, 18, false, true);
        b.SetColor(kBlack);
        b.AddTube({ 0.13f, 0, -0.92f }, { 0.38f, 0.03f, -0.94f }, 0.020f, 0.026f, 8, true, true);
        put(CarAccessory::Pans, b);
    }
    { // Key of a clockwork toy: turns around Z
        Builder b;
        b.SetColor(kGold);
        b.AddTube({ 0, 0, 0.05f }, { 0, 0, -0.34f }, 0.040f, 0.040f, 12, true, true);
        b.AddTube({ 0, 0, 0.02f }, { 0, 0, -0.03f }, 0.085f, 0.085f, 16, true, true);
        for (float s : { 1.0f, -1.0f }) for (int i = 0; i < 20; ++i) { // Two flat rings
            auto at = [&](int k, float r) { const float a = 2.0f * PI * static_cast<float>(k) / 20.0f; return Vector3{ s * 0.215f + r * std::cos(a), r * 0.9f * std::sin(a), 0.0f }; };
            const Vector3 i0 = at(i, 0.10f), i1 = at(i + 1, 0.10f), o0 = at(i, 0.19f), o1 = at(i + 1, 0.19f);
            auto z = [](Vector3 p, float d) { p.z = d; return p; };
            b.AddHexahedron(z(i0, -0.38f), z(o0, -0.38f), z(o1, -0.38f), z(i1, -0.38f), z(i0, -0.32f), z(o0, -0.32f), z(o1, -0.32f), z(i1, -0.32f));
        }
        put(CarAccessory::WindUpKey, b);
    }
    { // Toilet bolted to the back, facing the followers
        Builder b;
        b.SetColor(kPlastic);
        b.AddBox(0.0f, -0.09f, -0.24f, 0.34f, 0.04f, 0.56f);
        b.SetColor(kWhite);
        Turned(b, 0.0f, -0.32f, { { -0.07f, 0.12f }, { 0.02f, 0.095f }, { 0.10f, 0.13f }, { 0.20f, 0.19f }, { 0.25f, 0.20f } }, 20);
        b.AddBox(0.0f, 0.34f, -0.08f, 0.40f, 0.34f, 0.15f);
        b.AddBox(0.0f, 0.525f, -0.08f, 0.43f, 0.03f, 0.17f);
        Ring(b, { 0.0f, 0.265f, -0.32f }, 0.165f, 0.030f, 22);
        b.SetColor({ 92, 150, 186, 255 });
        b.AddTube({ 0, 0.250f, -0.32f }, { 0, 0.256f, -0.32f }, 0.14f, 0.14f, 20, false, true);
        b.SetColor({ 214, 214, 208, 255 }); // Lid, open
        b.AddTube({ 0, 0.44f, -0.165f }, { 0, 0.44f, -0.185f }, 0.17f, 0.17f, 20, true, true);
        b.SetColor(kGold);
        b.AddTube({ 0.14f, 0.45f, -0.155f }, { 0.08f, 0.44f, -0.175f }, 0.012f, 0.012f, 6, true, true);
        put(CarAccessory::Toilet, b);
    }
    { // Flamingo buoy
        Builder b;
        b.SetColor(kPink);
        Ring(b, { 0.0f, 0.09f, -0.02f }, 0.24f, 0.095f, 24);
        Bent(b, { { 0, 0.12f, 0.24f, 0.070f }, { 0, 0.28f, 0.33f, 0.058f }, { 0, 0.42f, 0.31f, 0.050f }, { 0, 0.52f, 0.23f, 0.048f }, { 0, 0.60f, 0.25f, 0.052f } }, 12);
        Ball(b, { 0, 0.62f, 0.29f }, { 0.070f, 0.068f, 0.085f }, 12, 8);
        Bent(b, { { 0, 0.14f, -0.24f, 0.075f }, { 0, 0.25f, -0.36f, 0.015f } }, 10);
        b.SetColor(kWhite);
        Bent(b, { { 0, 0.615f, 0.35f, 0.036f }, { 0, 0.59f, 0.42f, 0.028f } }, 10);
        b.SetColor(kBlack);
        Bent(b, { { 0, 0.59f, 0.42f, 0.028f }, { 0, 0.54f, 0.455f, 0.006f } }, 10);
        Eyes(b, 0.060f, 0.645f, 0.31f, 0.017f);
        put(CarAccessory::Flamingo, b);
    }
    { // Garden gnome
        Builder b;
        b.SetColor(kBlack);
        for (float s : { 1.0f, -1.0f }) Ball(b, { s * 0.065f, 0.035f, 0.03f }, { 0.055f, 0.04f, 0.09f }, 10, 6);
        b.SetColor({ 40, 78, 158, 255 });
        Turned(b, 0.0f, 0.0f, { { 0.04f, 0.12f }, { 0.14f, 0.145f }, { 0.27f, 0.105f }, { 0.31f, 0.06f } }, 16);
        b.SetColor(kBlack);
        b.AddTube({ 0, 0.135f, 0 }, { 0, 0.165f, 0 }, 0.150f, 0.147f, 16, true, true);
        b.SetColor(kGold); b.AddBox(0.0f, 0.15f, 0.150f, 0.05f, 0.04f, 0.02f);
        b.SetColor({ 218, 160, 128, 255 });
        Ball(b, { 0, 0.355f, 0.0f }, { 0.085f, 0.085f, 0.085f }, 14, 9);
        b.SetColor({ 226, 128, 108, 255 }); Ball(b, { 0, 0.352f, 0.095f }, { 0.026f, 0.024f, 0.026f }, 8, 6);
        b.SetColor(kWhite); // Beard
        Ball(b, { 0, 0.275f, 0.075f }, { 0.080f, 0.085f, 0.045f }, 12, 8);
        Bent(b, { { 0, 0.24f, 0.095f, 0.050f }, { 0, 0.15f, 0.12f, 0.008f } }, 8);
        b.SetColor(kRed);
        Bent(b, { { 0, 0.385f, -0.01f, 0.108f }, { 0, 0.50f, -0.02f, 0.062f }, { 0, 0.60f, -0.045f, 0.026f }, { 0, 0.66f, -0.09f, 0.006f } }, 14);
        for (float s : { 1.0f, -1.0f }) { b.SetColor({ 40, 78, 158, 255 }); Bent(b, { { s * 0.10f, 0.26f, 0, 0.040f }, { s * 0.17f, 0.18f, 0.05f, 0.034f } }, 8); b.SetColor({ 218, 160, 128, 255 }); Ball(b, { s * 0.175f, 0.165f, 0.06f }, { 0.032f, 0.032f, 0.032f }, 8, 6); }
        Eyes(b, 0.034f, 0.378f, 0.076f, 0.013f);
        put(CarAccessory::Gnome, b);
    }
    { // Shark fin, leaning back
        Builder b;
        b.SetColor({ 92, 108, 126, 255 });
        const float y[7] = { -0.03f, 0.10f, 0.22f, 0.33f, 0.42f, 0.49f, 0.53f }, f[7] = { 0.30f, 0.21f, 0.12f, 0.02f, -0.08f, -0.18f, -0.27f }, r[7] = { -0.24f, -0.19f, -0.17f, -0.18f, -0.21f, -0.25f, -0.29f };
        for (int i = 0; i < 6; ++i) {
            const float w0 = 0.052f * (1.0f - static_cast<float>(i) / 6.4f), w1 = 0.052f * (1.0f - static_cast<float>(i + 1) / 6.4f);
            for (float s : { 1.0f, -1.0f }) {
                const Vector3 a0{ 0, y[i], f[i] }, a1{ 0, y[i + 1], f[i + 1] }, m0{ s * w0, y[i], 0.45f * f[i] + 0.55f * r[i] }, m1{ s * w1, y[i + 1], 0.45f * f[i + 1] + 0.55f * r[i + 1] }, e0{ 0, y[i], r[i] }, e1{ 0, y[i + 1], r[i + 1] };
                b.AddQuadOutward(a0, m0, m1, a1, { s, 0.2f, 0.3f }); b.AddQuadOutward(m0, e0, e1, m1, { s, 0.2f, -0.3f });
            }
        }
        b.AddQuadOutward({ 0.012f, y[6], f[6] }, { -0.012f, y[6], f[6] }, { -0.012f, y[6], r[6] }, { 0.012f, y[6], r[6] }, { 0, 1, 0 });
        put(CarAccessory::SharkFin, b);
    }
    { // Rabbit ears
        Builder b;
        for (float s : { 1.0f, -1.0f }) {
            auto ear = [&](Color c, float w, float d, float dz, float y0, float y1) {
                b.SetColor(c);
                constexpr int kN = 12;
                for (int i = 0; i < kN; ++i) for (int q = 0; q < 12; ++q) {
                    auto at = [&](int k, int g) {
                        const float u = static_cast<float>(k) / kN, a = 2.0f * PI * static_cast<float>(g) / 12.0f, t = std::sqrt(std::max(0.0f, 1.0f - (2.0f * u - 0.86f) * (2.0f * u - 0.86f) / 1.30f)) * (0.55f + 0.45f * std::min(1.0f, u * 2.5f));
                        return Vector3{ s * (0.09f + 0.10f * u) + w * t * std::cos(a), y0 + (y1 - y0) * u, -0.10f * u + dz + d * t * std::sin(a) };
                    };
                    const float a = 2.0f * PI * (static_cast<float>(q) + 0.5f) / 12.0f;
                    b.AddQuadOutward(at(i, q), at(i, q + 1), at(i + 1, q + 1), at(i + 1, q), { std::cos(a), 0.0f, std::sin(a) });
                }
            };
            ear({ 214, 210, 204, 255 }, 0.085f, 0.036f, 0.0f, -0.02f, 0.62f);
            ear(kPink, 0.050f, 0.020f, 0.022f, 0.06f, 0.55f);
        }
        b.SetColor(kBlack); b.AddBox(0.0f, 0.0f, 0.0f, 0.34f, 0.025f, 0.08f);
        put(CarAccessory::BunnyEars, b);
    }
    { // Toaster on its shelf
        Builder b;
        b.SetColor(kPlastic);
        b.AddBox(0.0f, -0.03f, -0.17f, 0.36f, 0.03f, 0.38f);
        b.SetColor({ 176, 182, 192, 255 });
        b.AddBox(0.0f, 0.13f, -0.19f, 0.34f, 0.26f, 0.27f);
        b.SetColor(kRed);
        b.AddMirroredBox(0.18f, 0.13f, -0.19f, 0.03f, 0.27f, 0.28f);
        b.SetColor(kBlack);
        for (float z : { -0.14f, -0.24f }) b.AddBox(0.0f, 0.262f, z, 0.27f, 0.004f, 0.05f);
        b.AddBox(0.205f, 0.18f, -0.19f, 0.05f, 0.03f, 0.06f);
        put(CarAccessory::Toaster, b);

        Builder t;
        t.SetColor({ 150, 88, 36, 255 });
        t.AddBox(0.0f, 0.00f, 0.0f, 0.23f, 0.18f, 0.034f);
        for (float s : { 1.0f, -1.0f }) t.AddTube({ s * 0.065f, 0.09f, -0.017f }, { s * 0.065f, 0.09f, 0.017f }, 0.055f, 0.055f, 12, true, true);
        t.SetColor({ 212, 160, 88, 255 });
        t.AddBox(0.0f, 0.00f, 0.0f, 0.19f, 0.15f, 0.038f);
        out.toast = Finish(t);
    }
    { // Propeller of a plane: turns around Z
        Builder b;
        b.SetColor(kRed);
        Bent(b, { { 0, 0, -0.05f, 0.095f }, { 0, 0, 0.06f, 0.090f }, { 0, 0, 0.13f, 0.055f }, { 0, 0, 0.17f, 0.012f } }, 16);
        for (int k = 0; k < 3; ++k) {
            const float a = 2.0f * PI * static_cast<float>(k) / 3.0f, c = std::cos(a), s = std::sin(a);
            auto at = [&](float r, float w, float z) { return Vector3{ c * r - s * w, s * r + c * w, z }; };
            auto blade = [&](Color col, float r0, float r1, float w0, float w1) {
                b.SetColor(col);
                b.AddHexahedron(at(r0, -w0, 0.00f), at(r0, w0, 0.035f), at(r0, w0, 0.055f), at(r0, -w0, 0.02f), at(r1, -w1, 0.015f), at(r1, w1, 0.035f), at(r1, w1, 0.048f), at(r1, -w1, 0.028f));
            };
            blade({ 128, 84, 44, 255 }, 0.05f, 0.24f, 0.030f, 0.062f);
            blade({ 128, 84, 44, 255 }, 0.24f, 0.42f, 0.062f, 0.052f);
            blade(kYellow, 0.42f, 0.50f, 0.052f, 0.030f);
        }
        put(CarAccessory::Propeller, b, 25.0f);
    }
    { // Giant crown
        Builder b;
        constexpr int kPoints = 8;
        const float r0 = 0.27f, r1 = 0.32f;
        b.SetColor({ 128, 22, 44, 255 }); Ball(b, { 0, 0.10f, 0 }, { 0.24f, 0.22f, 0.24f }, 16, 9); // Velvet
        for (int i = 0; i < kPoints; ++i) {
            const float a0 = 2.0f * PI * static_cast<float>(i) / kPoints, a1 = 2.0f * PI * static_cast<float>(i + 1) / kPoints, am = 0.5f * (a0 + a1);
            auto at = [](float a, float r, float y) { return Vector3{ r * std::cos(a), y, r * std::sin(a) }; };
            const Vector3 o{ std::cos(am), 0.0f, std::sin(am) }, in = Vector3Negate(o);
            b.SetColor(kGold);
            b.AddQuadOutward(at(a0, r0, 0.0f), at(a1, r0, 0.0f), at(a1, r1, 0.22f), at(a0, r1, 0.22f), o);
            b.AddQuadOutward(at(a0, r0 - 0.02f, 0.0f), at(a1, r0 - 0.02f, 0.0f), at(a1, r1 - 0.02f, 0.22f), at(a0, r1 - 0.02f, 0.22f), in);
            b.AddTriOutward(at(a0, r1, 0.22f), at(a1, r1, 0.22f), at(am, r1 + 0.03f, 0.44f), o);
            b.AddTriOutward(at(a0, r1 - 0.02f, 0.22f), at(a1, r1 - 0.02f, 0.22f), at(am, r1 + 0.03f, 0.44f), in);
            b.AddTube(at(a0, r0 + 0.004f, 0.03f), at(a1, r0 + 0.004f, 0.03f), 0.028f, 0.028f, 6);
            Ball(b, at(am, r1 + 0.03f, 0.45f), { 0.032f, 0.032f, 0.032f }, 8, 6);
            b.SetColor(i % 2 ? Color{ 190, 24, 40, 255 } : Color{ 30, 84, 190, 255 });
            Ball(b, at(am, 0.285f, 0.13f), { 0.034f, 0.045f, 0.034f }, 8, 6);
        }
        put(CarAccessory::Crown, b);
    }
    { // Pop-corn
        Builder b;
        b.SetColor({ 232, 220, 188, 255 });
        for (Vector3 p : { Vector3{ 0.06f, 0.02f, 0.01f }, { -0.05f, 0.04f, 0.04f }, { 0.0f, 0.06f, -0.06f }, { 0.01f, -0.05f, 0.03f } }) Ball(b, p, { 0.075f, 0.065f, 0.070f }, 8, 6);
        b.SetColor({ 214, 158, 52, 255 });
        Ball(b, { 0.0f, 0.0f, 0.0f }, { 0.08f, 0.06f, 0.08f }, 8, 6);
        out.popcorn = Finish(b);
    }
}

} // namespace game

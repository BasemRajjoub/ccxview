/* t_viewcube.h -- unit tests for src/viewcube.c (the view cube's geometry). */
#ifndef CV_T_VIEWCUBE_H
#define CV_T_VIEWCUBE_H

#include "../src/viewcube.h"

static void test_viewcube(void) {
    /* 26 regions: 6 faces, 12 edges, 8 corners, each direction unit and distinct */
    int kinds[4] = { 0, 0, 0, 0 };
    for (int r = 0; r < CV_VC_REGIONS; r++) {
        int k = cv_vc_region_kind(r);
        kinds[k]++;
        float d[3];
        cv_vc_region_dir(r, d);
        if (k) CHECK_NEAR(d[0] * d[0] + d[1] * d[1] + d[2] * d[2], 1, 1e-5);
    }
    CHECK_EQ(kinds[0], 1); CHECK_EQ(kinds[1], 6); CHECK_EQ(kinds[2], 12); CHECK_EQ(kinds[3], 8);
    CHECK_EQ(cv_vc_region(0, 0, 0), -1);
    float d[3];
    cv_vc_region_dir(cv_vc_region(1, 1, 0), d);
    CHECK_NEAR(d[0], 0.70710678, 1e-5); CHECK_NEAR(d[1], 0.70710678, 1e-5); CHECK_NEAR(d[2], 0, 0);
    cv_vc_region_dir(cv_vc_region(-1, 1, 1), d);
    CHECK_NEAR(d[0], -0.57735, 1e-4); CHECK_NEAR(d[2], 0.57735, 1e-4);

    /* looking from +Z with +Y up: the +Z face centre is the middle, a corner of it is the +X+Y+Z corner */
    const float right[3] = { 1, 0, 0 }, up[3] = { 0, 1, 0 }, eye[3] = { 0, 0, 1 };
    CHECK(cv_vc_face_visible(4, eye)); CHECK(!cv_vc_face_visible(5, eye)); CHECK(!cv_vc_face_visible(0, eye));
    CHECK_EQ(cv_vc_hit(right, up, eye, 0, 0), cv_vc_region(0, 0, 1));
    CHECK_EQ(cv_vc_hit(right, up, eye, 0.7f, 0.7f), cv_vc_region(1, 1, 1));
    CHECK_EQ(cv_vc_hit(right, up, eye, 0.9f, 0.9f), -1);     /* the chamfer cuts the tip of the corner off the outline */
    CHECK_EQ(cv_vc_hit(right, up, eye, -0.9f, 0.0f), cv_vc_region(-1, 0, 1));
    CHECK_EQ(cv_vc_hit(right, up, eye, 0.0f, -0.9f), cv_vc_region(0, -1, 1));
    CHECK_EQ(cv_vc_hit(right, up, eye, 1.1f, 0), -1);
    CHECK_EQ(cv_vc_hit(right, up, eye, 0, -1.2f), -1);

    /* isometric-like: every hit region is on the visible side, the three faces show */
    float e[3] = { 0.5774f, 0.5774f, 0.5774f };
    float r2[3] = { 0.7071f, 0, -0.7071f }, u2[3] = { -0.4082f, 0.8165f, -0.4082f };
    int faces = 0;
    for (int f = 0; f < 6; f++) faces += cv_vc_face_visible(f, e);
    CHECK_EQ(faces, 3);
    int hits[CV_VC_REGIONS] = { 0 };
    for (float y = -1.5f; y <= 1.5f; y += 0.02f)
        for (float x = -1.5f; x <= 1.5f; x += 0.02f) {
            int r = cv_vc_hit(r2, u2, e, x, y);
            if (r < 0) continue;
            hits[r]++;
            cv_vc_region_dir(r, d);
            CHECK(d[0] * e[0] > 1e-4f || d[1] * e[1] > 1e-4f || d[2] * e[2] > 1e-4f);   /* it touches a visible face */
        }
    CHECK(hits[cv_vc_region(1, 1, 1)] > 0);       /* the corner nearest us is in the middle */
    CHECK(hits[cv_vc_region(-1, -1, -1)] == 0);
    CHECK(hits[cv_vc_region(1, 0, 0)] > 0 && hits[cv_vc_region(0, 1, 0)] > 0 && hits[cv_vc_region(0, 0, 1)] > 0);
    CHECK(hits[cv_vc_region(-1, 0, 0)] == 0);
    /* the cube centre projects to the origin, a corner to its hexagon */
    float p[3] = { 1, 1, 1 }, sx, sy;
    cv_vc_project(r2, u2, p, &sx, &sy);
    CHECK_NEAR(sx, 0, 1e-3); CHECK_NEAR(sy, 0, 1e-3);
    CHECK_EQ(cv_vc_hit(r2, u2, e, sx, sy), cv_vc_region(1, 1, 1));

    CHECK(!strcmp(cv_vc_face_label(3, true), "Front"));
    CHECK(!strcmp(cv_vc_face_label(4, true), "Top"));
    CHECK(!strcmp(cv_vc_face_label(4, false), "Front"));
    CHECK(!strcmp(cv_vc_face_label(2, false), "Top"));
    CHECK(!strcmp(cv_vc_face_label(0, true), "Right"));

    /* every region's polygon lies on its plane, inside all the others, wound outward */
    for (int r = 0; r < CV_VC_REGIONS; r++) {
        int k = cv_vc_region_kind(r);
        if (!k) continue;
        float v[4][3], dr[3];
        int n = cv_vc_region_poly(r, v);
        CHECK_EQ(n, k == 3 ? 3 : 4);
        cv_vc_region_dir(r, dr);
        for (int i = 0; i < n; i++) {
            for (int q = 0; q < CV_VC_REGIONS; q++) {
                int kq = cv_vc_region_kind(q);
                if (!kq) continue;
                float dq[3], nq[3];
                cv_vc_region_dir(q, dq);
                float len = kq == 1 ? 1.f : kq == 2 ? 1.41421356f : 1.7320508f;
                for (int c = 0; c < 3; c++) nq[c] = dq[c] * len;
                float s = nq[0] * v[i][0] + nq[1] * v[i][1] + nq[2] * v[i][2];
                CHECK(s <= 1.f + (kq - 1) * CV_VC_K + 1e-5f);
                if (q == r) CHECK_NEAR(s, 1.f + (kq - 1) * CV_VC_K, 1e-5);
            }
        }
        float e1[3], e2[3];
        for (int c = 0; c < 3; c++) { e1[c] = v[1][c] - v[0][c]; e2[c] = v[2][c] - v[0][c]; }
        float cr[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        CHECK(cr[0] * dr[0] + cr[1] * dr[1] + cr[2] * dr[2] > 0);
    }

    /* the label axes: right x up is the outward normal; Front reads with the up axis up; Top is upright from the Front */
    for (int upz = 0; upz < 2; upz++)
        for (int f = 0; f < 6; f++) {
            float rr[3], uu[3], n[3];
            cv_vc_label_axes(f, upz, rr, uu);
            cv_vc_face_normal(f, n);
            float c[3] = { rr[1] * uu[2] - rr[2] * uu[1], rr[2] * uu[0] - rr[0] * uu[2], rr[0] * uu[1] - rr[1] * uu[0] };
            CHECK_NEAR(c[0], n[0], 1e-6); CHECK_NEAR(c[1], n[1], 1e-6); CHECK_NEAR(c[2], n[2], 1e-6);
            float p[3];
            cv_vc_label_point(f, upz, 1, 1, p);
            CHECK_NEAR(p[f / 2], n[f / 2] + 0, 1e-6);
        }
    float lr[3], lu[3];
    cv_vc_label_axes(3, true, lr, lu);                       /* Front, Z up: reads towards +X, up is +Z */
    CHECK_NEAR(lr[0], 1, 1e-6); CHECK_NEAR(lu[2], 1, 1e-6);
    cv_vc_label_axes(4, true, lr, lu);                       /* Top, Z up: up is away from the Front, +Y */
    CHECK_NEAR(lr[0], 1, 1e-6); CHECK_NEAR(lu[1], 1, 1e-6);
    cv_vc_label_axes(5, true, lr, lu);                       /* Bottom: up is towards the Front */
    CHECK_NEAR(lr[0], 1, 1e-6); CHECK_NEAR(lu[1], -1, 1e-6);
    cv_vc_label_axes(4, false, lr, lu);                      /* Front, Y up (+Z) */
    CHECK_NEAR(lr[0], 1, 1e-6); CHECK_NEAR(lu[1], 1, 1e-6);
    cv_vc_label_axes(2, false, lr, lu);                      /* Top, Y up: up is -Z, away from the Front */
    CHECK_NEAR(lr[0], 1, 1e-6); CHECK_NEAR(lu[2], -1, 1e-6);
    cv_vc_label_axes(0, true, lr, lu);                       /* Right: reads towards +Y */
    CHECK_NEAR(lr[1], 1, 1e-6);

    /* the arrows: the model turns left (the right comes to the front); four turns are the identity; roll keeps the eye */
    float e2v[3], u2v[3];
    cv_vc_arrow(CV_VC_TURN_L, eye, up, e2v, u2v);
    CHECK_NEAR(e2v[0], 1, 1e-5); CHECK_NEAR(e2v[2], 0, 1e-5); CHECK_NEAR(u2v[1], 1, 1e-6);
    cv_vc_arrow(CV_VC_TURN_R, eye, up, e2v, u2v);
    CHECK_NEAR(e2v[0], -1, 1e-5);
    cv_vc_arrow(CV_VC_ROLL_CW, eye, up, e2v, u2v);
    CHECK_NEAR(e2v[2], 1, 1e-6); CHECK_NEAR(u2v[0], -1, 1e-5); CHECK_NEAR(u2v[1], 0, 1e-5);
    cv_vc_arrow(CV_VC_ROLL_CCW, eye, up, e2v, u2v);
    CHECK_NEAR(u2v[0], 1, 1e-5);
    float ce[3] = { eye[0], eye[1], eye[2] }, cu[3] = { up[0], up[1], up[2] };
    for (int i = 0; i < 4; i++) { float te[3], tu[3]; cv_vc_arrow(CV_VC_TURN_L, ce, cu, te, tu); memcpy(ce, te, sizeof ce); memcpy(cu, tu, sizeof cu); }
    CHECK_NEAR(ce[2], 1, 1e-4); CHECK_NEAR(ce[0], 0, 1e-4);

    /* the balls: from +Z the +Z ball is nearest, drawn last, and wins the hit at the centre over -Z behind it */
    cv_vc_ball b[6];
    cv_vc_balls(right, up, eye, b);
    CHECK_EQ(b[5].axis, 2); CHECK(!b[5].neg); CHECK(b[0].neg && b[0].axis == 2);
    for (int i = 1; i < 6; i++) CHECK(b[i].z >= b[i - 1].z);
    int bh = cv_vc_ball_hit(b, 0.f, 0.f, 0.2f);
    CHECK(bh == 5);
    bh = cv_vc_ball_hit(b, 1.f, 0.f, 0.2f);
    CHECK(bh >= 0 && b[bh].axis == 0 && !b[bh].neg);
    CHECK_EQ(cv_vc_ball_hit(b, 0.5f, 0.5f, 0.1f), -1);
    cv_vc_ball_dir(&b[0], d);
    CHECK_NEAR(d[2], -1, 0);

    /* the home view as text */
    cv_vc_home h = { .set = true, .ortho = true, .free = true, .up_z = true, .target = { 1.5f, -2.f, 3.25f }, .dist = 12.5f,
                     .yaw = 0.5f, .pitch = -0.25f, .fdir = { 0, 0.6f, 0.8f }, .fup = { 0, -0.8f, 0.6f } };
    char txt[400];
    cv_vc_home_format(&h, txt, sizeof txt);
    cv_vc_home g;
    CHECK(cv_vc_home_parse(txt, &g));
    CHECK(g.set && g.ortho && g.free && g.up_z);
    CHECK_NEAR(g.target[2], 3.25, 1e-6); CHECK_NEAR(g.dist, 12.5, 1e-6); CHECK_NEAR(g.fup[1], -0.8, 1e-6); CHECK_NEAR(g.pitch, -0.25, 1e-6);
    h.set = false;
    cv_vc_home_format(&h, txt, sizeof txt);
    CHECK(txt[0] == 0 && !cv_vc_home_parse(txt, &g) && !g.set);
    CHECK(!cv_vc_home_parse("1 2 3", &g));
    CHECK(!cv_vc_home_parse("1 0 0 0 -4 0 0 0 0 1 0 1 0 0 0 0", &g));     /* a negative distance */
}

#endif

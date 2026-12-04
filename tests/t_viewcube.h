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

    /* a face's 9 cells are 9 different regions with the face in the middle one */
    for (int f = 0; f < 6; f++) {
        float n[3];
        cv_vc_face_normal(f, n);
        int seen[CV_VC_REGIONS] = { 0 };
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) seen[cv_vc_cell_region(f, i, j)]++;
        int distinct = 0;
        for (int r = 0; r < CV_VC_REGIONS; r++) distinct += seen[r] == 1;
        CHECK_EQ(distinct, 9);
        cv_vc_region_dir(cv_vc_cell_region(f, 1, 1), d);
        CHECK_NEAR(d[0], n[0], 1e-6); CHECK_NEAR(d[1], n[1], 1e-6); CHECK_NEAR(d[2], n[2], 1e-6);
        float p[3] = { 9, 9, 9 };
        cv_vc_face_point(f, 0.25f, -0.5f, p);
        CHECK_NEAR(p[f / 2], n[f / 2], 0);
    }

    /* looking from +Z with +Y up: the +Z face centre is the middle, a corner of it is the +X+Y+Z corner */
    const float right[3] = { 1, 0, 0 }, up[3] = { 0, 1, 0 }, eye[3] = { 0, 0, 1 };
    CHECK(cv_vc_face_visible(4, eye)); CHECK(!cv_vc_face_visible(5, eye)); CHECK(!cv_vc_face_visible(0, eye));
    CHECK_EQ(cv_vc_hit(right, up, eye, 0, 0), cv_vc_region(0, 0, 1));
    CHECK_EQ(cv_vc_hit(right, up, eye, 0.9f, 0.9f), cv_vc_region(1, 1, 1));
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
}

#endif

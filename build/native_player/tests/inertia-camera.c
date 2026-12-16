// Exercise the actual camera adapter and settings reader. A parallel native
// integrator uses the default parameters from Bunker PR #28, without a pack.
#include "../external-follow.h"
#include <assert.h>
#include <stdio.h>

typedef struct {
    ExternalFollow state;
    FreeCamPose pose;
    FreeCamAnchor actor;
    AcParams baseline;
    AcState reference;
    ExternalPlayer config;
    float dt;
    int wall, floor;
} Case;

static int frames;
static float position_error, angle_error;

static float world(void *ctx, int kind, const float *from, const float *dir, float limit, float *normal) {
    (void)kind;
    Case *t = ctx;
    int axis = t->wall ? 2 : 1;
    if ((!t->wall && !t->floor) || dir[axis] >= 0) return -1;
    float distance = (from[axis] + (t->wall ? 1.5f : 0.f)) / -dir[axis];
    if (distance < 0 || distance > limit) return -1;
    normal[0] = normal[1] = normal[2] = 0;
    normal[axis] = 1;
    return distance;
}

static Case begin(int hz, float heading, float elevation) {
    Case t = {0};
    FILE *f = tmpfile();
    assert(f);
    fputs("freeCamera=1\nfollow.inertia=1\nfollow.distance=380\nfollow.height=170\nfollow.pitch=4\n"
          "follow.runDistance=480\nfollow.sprintDistance=500\nfollow.sensitivity=100\n"
          "follow.runSpeed=200\nfollow.sprintSpeed=600\n",f);
    rewind(f);
    t.config = external_read_player(f);
    assert(t.config.inertia && t.config.sensitivity == 100);
    t.dt = 1.f / hz;
    ac_defaults(&t.baseline);
    const float target[] = {0,t.baseline.pivot,0};
    float back[3];
    ac_vec(heading,elevation,back);
    for (int i=0;i<3;i++) t.pose.position[i] = target[i] + 3.8f * back[i];
    ac_begin(&t.baseline,&t.reference,target,t.pose.position);
    // Attach both drivers before the first movement sample.
    external_motion_step(&t.state,&t.pose,&t.config,&t.actor,0,(ExternalSticks){0},0,0,0,NULL,NULL);
    return t;
}

static void step(Case *t, ExternalSticks pad, int center) {
    AcCast cast = t->wall || t->floor ? world : NULL;
    if (center) ac_reset(&t->baseline,&t->reference,t->actor.yaw);
    ac_stick(&t->baseline,&t->reference,pad.rx,pad.ry);
    ac_step(&t->baseline,&t->reference,t->dt,t->actor.position,t->actor.yaw,pad.lx,pad.ly,cast,t);
    if (cast) ac_guard(&t->baseline,&t->reference,cast,t);
    external_motion_step(&t->state,&t->pose,&t->config,&t->actor,t->dt,pad,0,0,center,cast,t);
    frames++;
    for (int i=0;i<3;i++) {
        assert(isfinite(t->pose.position[i]));
        position_error = fmaxf(position_error,fabsf(t->pose.position[i]-t->reference.cam[i]));
    }
    assert(isfinite(t->pose.yaw) && isfinite(t->pose.pitch));
    angle_error = fmaxf(angle_error,fabsf(remainderf(t->pose.yaw-t->reference.yaw,360)));
    angle_error = fmaxf(angle_error,fabsf(t->pose.pitch+t->reference.pitch));
    if (position_error >= .0001f || angle_error >= .001f)
        fprintf(stderr, "Frame %d: position error %.7f m, angular error %.7f degrees (yaw %f, baseline %f)\n",
                frames,position_error,angle_error,t->pose.yaw,t->reference.yaw);
    assert(position_error < .0001f && angle_error < .001f && t->pose.fov == 50);
}

static void turn(int fps) {
    Case t = begin(fps,0,-4);
    for (int i=0;i<fps;i++) step(&t,(ExternalSticks){0,0,.2f,-.15f},0);
    assert(fabsf(t.state.motion.yaw_cmd)<.001f);
    for (int i=0;i<fps*4;i++) step(&t,(ExternalSticks){0,0,1,0},0);
    assert(fabsf(t.state.motion.yaw_cmd-492)<.05f);
    if (fps==60) {
        assert(fabsf(t.state.motion.arm-2.51f)<.02f);
        printf("Full stick 4 s: %.2f deg, arm %.3f m\n",t.state.motion.yaw_cmd,t.state.motion.arm);
    }
    for (int i=0;i<fps*2;i++) step(&t,(ExternalSticks){0,0,0,1},0);
    assert(t.state.motion.pitch_cmd==72);
    for (int i=0;i<fps*2;i++) step(&t,(ExternalSticks){0,0,0,-1},0);
    assert(t.state.motion.pitch_cmd==-72);
    for (int i=0;i<fps;i++) step(&t,(ExternalSticks){0},0);
    assert(fabsf(t.pose.pitch-72)<.5f);
}

static void travel(int fps) {
    Case t = begin(fps,0,-4);
    t.actor.yaw = 90;
    for (int i=0;i<fps*3;i++) {
        t.actor.position[0] += t.dt;
        step(&t,(ExternalSticks){1,0,0,0},0);
    }
    assert(!t.state.motion.running && fabsf(t.state.motion.yaw_cmd)<.001f);
    float before=0;
    for (int i=0;i<fps*7;i++) {
        if (i==fps*6) before = t.state.motion.yaw_cmd;
        t.actor.yaw = t.state.motion.yaw_cmd + 90;
        t.actor.position[0] += sinf(t.actor.yaw/57.29578f)*3.73f*t.dt;
        t.actor.position[2] += cosf(t.actor.yaw/57.29578f)*3.73f*t.dt;
        step(&t,(ExternalSticks){1,0,0,0},0);
    }
    assert(t.state.motion.running && fabsf(t.state.motion.yaw_cmd-before-30)<.3f);
    if (fps==60) printf("Side run: %.2f deg/s\n",t.state.motion.yaw_cmd-before);
    t = begin(fps,0,-4);
    for (int i=0;i<fps*8;i++) {
        t.actor.position[2] += 3.73f*t.dt;
        step(&t,(ExternalSticks){0,1,0,0},0);
    }
    assert(fabsf(t.actor.position[2] - t.state.motion.look[2] - .443f) < .02f);
    t.actor.position[2] += 25;
    step(&t,(ExternalSticks){0,1,0,0},0);
    assert(fabsf(t.actor.position[2]-t.state.motion.look[2])<1);
}

static void contact(void) {
    Case t=begin(60,0,0);
    t.wall=1;
    for (int i=0;i<180;i++) step(&t,(ExternalSticks){0},0);
    float near=t.state.motion.arm;
    assert(fabsf(near-1.25f)<.02f);
    t.wall=0;
    for (int i=0;i<74;i++) step(&t,(ExternalSticks){0},0);
    printf("Wall: %.3f m, recovered to %.3f m in 74 frames\n",near,t.state.motion.arm);
    assert(t.state.motion.arm>2.6f && t.state.motion.arm<3.05f);
    t=begin(60,0,0);
    t.floor=1;
    for (int i=0;i<300;i++) step(&t,(ExternalSticks){0,0,0,1},0);
    assert(t.pose.position[1]>.18f && t.pose.position[1]<.3f);
    assert(fabsf(fabsf(t.state.motion.look[0])-1)<.05f);
}

static void recenter(void) {
    Case t=begin(60,10,-40);
    t.actor.yaw=100;
    for (int i=0;i<9;i++) step(&t,(ExternalSticks){0},i==0);
    assert(fabsf(t.state.motion.yaw_cmd-10)<.01f);
    for (int i=0;i<16;i++) step(&t,(ExternalSticks){0,0,1,1},0);
    assert(!t.state.motion.rs && fabsf(t.state.motion.yaw_cmd-100)<.01f);
    for (int i=0;i<60;i++) step(&t,(ExternalSticks){0},0);
    assert(fabsf(t.pose.yaw-100)<1 && fabsf(t.pose.pitch)<1);
    step(&t,(ExternalSticks){0},1);
    step(&t,(ExternalSticks){0},1);
    assert(!t.state.motion.rs);
}

static void options(void) {
    Case t=begin(60,0,0);
    t.wall=1;
    t.config.collision=0;
    t.config.fov=65;
    t.config.sensitivity=50;
    t.config.shoulder=45;
    t.config.tracking=0;
    t.config.distance=600;
    for (int i=0;i<600;i++) external_motion_step(&t.state,&t.pose,&t.config,&t.actor,t.dt,
                                                 (ExternalSticks){0},0,0,0,world,&t);
    assert(fabsf(t.pose.position[0]-.45f)<.01f && fabsf(t.pose.position[2]+6)<.01f);
    assert(t.pose.fov==65);
    for (int i=0;i<60;i++) external_motion_step(&t.state,&t.pose,&t.config,&t.actor,t.dt,
                                                (ExternalSticks){0,0,1,0},0,0,0,NULL,NULL);
    assert(fabsf(t.state.motion.yaw_cmd-61.5f)<.01f);
    external_motion_step(&t.state,&t.pose,&t.config,&t.actor,t.dt,(ExternalSticks){0},4,5,0,NULL,NULL);
    assert(fabsf(t.state.motion.yaw_cmd-65.5f)<.01f && fabsf(t.state.motion.pitch_cmd+5)<.01f);
}

int main(void) {
    int rates[] = {30,60,144,240};
    for (int i=0;i<4;i++) {
        turn(rates[i]);
        travel(rates[i]);
    }
    contact();
    recenter();
    options();
    printf("PR #28 comparison: %d frames, max absolute errors %.7f m and %.7f degrees\n",
           frames,position_error,angle_error);
    return 0;
}

/* The native side consumes no executable pack data. */
#include "../external-follow.h"
#include <assert.h>
#include <stdio.h>
static int casts;
static float wall(float *origin, float *ray, float length) {
    assert(fabsf(origin[1]-1.4f)<.001f);
    assert(fabsf(ray[0]*ray[0]+ray[1]*ray[1]+ray[2]*ray[2]-1.f)<.001f);
    casts++;
    return fminf(.8f,length);
}

static float trial(ExternalPlayer config, int fps) {
    FreeCamAnchor a = {{0,0,0}, 0};
    FreeCamPose p = {0};
    ExternalFollow state = {0};
    external_follow_step(&state,&p,&config,&a,.01f,0,0,0,NULL);
    assert(p.position[2]<-3.8f && p.pitch==12 && p.fov==50);
    float smallest=5;
    for (int i=1;i<=fps;i++) {
        a.position[0]=4.f*i/fps;
        external_follow_step(&state,&p,&config,&a,1.f/fps,0,0,0,NULL);
        smallest=fminf(smallest,state.radius);
    }
    assert(state.yaw>89 && state.yaw<91 && smallest<3.9f);
    float after=state.yaw;
    external_follow_step(&state,&p,&config,&a,.016f,40,100,0,NULL);
    assert(p.yaw>129 && p.pitch==70);
    a.yaw=-175;
    external_follow_step(&state,&p,&config,&a,.016f,0,0,1,wall);
    assert(p.yaw==-175 && p.pitch==12 && state.radius<=.721f);
    int before=casts;
    config.collision=0;
    external_follow_step(&state,&p,&config,&a,.016f,0,0,0,wall);
    assert(casts==before && state.radius>.72f && state.radius<1.1f);
    a.yaw=35;
    a.position[0]+=18;
    external_follow_step(&state,&p,&config,&a,.016f,0,0,0,NULL);
    assert(p.yaw==35 && state.radius==4);
    return after;
}

int main(void) {
    ExternalPlayer fallback=external_read_player(NULL);
    assert(fallback.free_camera==-1 && fallback.distance==0);
    assert(external_switch(1,fallback.startup)==1 && external_switch(1,0)==0);
    FILE *config=tmpfile();
    assert(config);
    fputs("freeCamera=1\nrealTimeBattles=0\nskipStartup=1\nskipMamaNews=1\nhideRewardCounts=0\n"
          "hideRoulette=1\nnoDeath=1\noneHit=0\nstoryBattles=1\nzeroCooldown=1\n"
          "follow.distance=400\nfollow.fov=12345678\nfollow.pitch=1oops\n",config);
    rewind(config);
    ExternalPlayer p=external_read_player(config);
    assert(p.free_camera==1 && p.real_time==0 && p.startup==1 && p.news==1 && p.counts==0 && p.roulette==1);
    assert(p.no_death==1 && p.one_hit==0 && p.story==1 && p.zero_cooldown==1);
    assert(p.fov==50 && p.pitch==12 && p.distance==400);
    float low=trial(p,30), medium=trial(p,60), high=trial(p,120);
    assert(fabsf(low-medium)<.1f && fabsf(low-high)<.1f && casts==3);
    puts("PASS: player settings, follow at 30/60/120 Hz, orbit, wall, recenter and warp");
}

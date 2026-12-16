#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

/*
An example of rollback using a VERY simplified game state.

    The problem: two players, and each one's inputs take `DELAY` frames
    to reach the other. We could wait for them (input delay) but then
    every action feels laggy. Instead we GUESS the remote player's input,
    run the game forward anyway, and fix it later if we guessed wrong.

        frame:       5  6  7  8  9
        remote real: R  R  L  L  L        <- what they actually pressed
        we guessed:  R  R  R  R  R        <- "same as the last one we know for sure"

    When the real frame 7 input arrives (DELAY frames late) and says L
    instead of R, our state from frame 7 onward is wrong. So we:

        1. restore the saved state from the start of frame 7
        2. re-run frames 7..now with the corrected inputs

    ...all within a single displayed frame, so the player never sees it.

    This only works if the simulation is DETERMINISTIC. Same state and
    same inputs must always give the same next state, on every machine.
    Floating point ops are a common way to break that (different compilers
    and CPUs can round differently), so positions are 16.16 fixed point:
    an int32 where the low 16 bits are the fraction.

        1.5 in 16.16  =  00000000 00000001 . 10000000 00000000
                      =  0x00018000

    An alternative to this would be utilizing standardized types/typedefs
    and battling with various compilers (I can't gaurantee this would be)
    the case but it's likely in practice. However, we skip this :3.
*/
#define FP_SHIFT 16
#define FP_ONE (1 << FP_SHIFT)

#define INPUT_LEFT 1
#define INPUT_RIGHT 2

#define NUM_PLAYERS 2
#define RING 64        // amnt of frames to retain (needs to be > DELAY)
#define DELAY 5
#define NUM_FRAMES 600

typedef struct {
    int32_t x[NUM_PLAYERS];
    int32_t vx[NUM_PLAYERS];
} GameState;

typedef struct {
    GameState states[RING];                  // state at the START of each frame
    uint8_t known[RING];                    // whether we actually got the remote input
    uint8_t inputs[RING][NUM_PLAYERS];       // inputs we used to simulate each frame
    GameState current;                       // start of the frame we haven't simulated yet
    int frame;

    int rollbacks;
    int frames_resimulated;
} Sim;


void step(GameState* s, uint8_t* in){
    for (int p = 0; p < NUM_PLAYERS; p++){
        if (in[p] & INPUT_RIGHT){s->vx[p] += FP_ONE / 8;}
        if (in[p] & INPUT_LEFT){s->vx[p] -= FP_ONE / 8;}

        // friction
        // equivalent to floor(v/16), without assuming signed right shift
        int32_t v = s->vx[p];
        s->vx[p] -= v/16 - (v < 0 && v%16 != 0);

        s->x[p] += s->vx[p];
    }
}

// hash the state for the sake of comparing the results of our 2 simulations
uint32_t checksum(GameState* s){
    uint32_t h = 2166136261u;
    // hash the bytes of each int in a fixed order rather than hashing a struct
    for (int p=0; p<NUM_PLAYERS; p++){
        uint32_t vals[2] = {(uint32_t)s->x[p],(uint32_t)s->vx[p]};
        for (int j=0; j<2; j++){
            for (int i=0; i<4; i++){
                h ^= (vals[j] >> (8*i)) & 0xff;
                h *= 16777619u;
            }
        }
    }

    return h;
}


// stand-ins for real players. Held for 20 frames at a time, so inputs
// have runs in them, which is what makes "same as last frame" a decent guess
uint8_t script_input(int player, int frame){
    uint32_t h = (uint32_t)(frame / 20) * 2654435761u + (uint32_t)player * 40503u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return h % 3; // 0 = nothing, 1 = left, 2 = right
}


// simulate from (inclusive) to (exclusive), replacing the saved states as we go
void resimulate(Sim* sim, int from, int to){
    GameState s = sim->states[from % RING];

    for (int f = from; f < to; f++){
        sim->states[f % RING] = s;
        step(&s, sim->inputs[f % RING]);
    }

    sim->current = s;
}

/*
    For any frame whose input we don't yet have, we use the last input
    preceding that frame. If we get an input for a frame in the past,
    we need to correct not only that frame but all predictions based on
    it (up until the next known input).
*/
int receive(Sim* sim, int f, uint8_t in){
    int c = sim->frame;
    if (f < 0 || f >= c || c-f > RING){return -1;}
    int idx = f%RING;
    if (sim->known[idx]){return sim->inputs[idx][1] == in ? 0 : -1;}
    int changed = sim->inputs[idx][1] != in;
    sim->known[idx] = 1;
    sim->inputs[idx][1] = in;
    for (int i=f+1; i<c && !sim->known[i%RING]; i++){
        if (sim->inputs[i%RING][1] != in){changed = 1;}
        sim->inputs[i%RING][1] = in;
    }
    if (changed){
        resimulate(sim,f,c);
        sim->rollbacks++;
        sim->frames_resimulated += c-f;
    }
    return changed;
}

void advance(Sim* sim){
    int c = sim->frame;
    int idx = c%RING;
    uint8_t guess = c ? sim->inputs[(c-1)%RING][1] : 0;
    sim->known[idx] = 0;
    sim->states[idx] = sim->current;
    sim->inputs[idx][0] = script_input(0,c);
    sim->inputs[idx][1] = guess;
    step(&sim->current,sim->inputs[idx]);
    sim->frame++;

}


// each input arrives once, but not necessarily in the order we made them
int arrival(int f){return f + 1 + (f*7 % DELAY);}

void deliver(Sim* sim, int now){
    for (int f=now-DELAY; f<now && f<NUM_FRAMES; f++){
        if (f>=0 && arrival(f)==now){receive(sim,f,script_input(1,f));}
    }
}

int main(){
    static Sim sim;
    memset(&sim, 0, sizeof(sim));

    for (int i = 0; i < NUM_FRAMES; i++){
        advance(&sim);
        deliver(&sim,i);
    }

    // anything still in flight at the end. The last DELAY remote inputs haven't
    // reached us yet, so catch up on those before comparing.
    for (int i=NUM_FRAMES; i<NUM_FRAMES+DELAY; i++){deliver(&sim,i);}


    // what a machine which waited for every input would have computed
    GameState truth;
    memset(&truth, 0, sizeof(truth));
    for (int f = 0; f < NUM_FRAMES; f++){
        uint8_t in[NUM_PLAYERS] = {script_input(0, f), script_input(1, f)};
        step(&truth, in);
    }

    printf("frames:      %d (input delay <= %d)\n", NUM_FRAMES, DELAY);
    printf("rollbacks:   %d (%d frames resimulated, %.1f per rollback)\n",
           sim.rollbacks, sim.frames_resimulated,
           sim.rollbacks ? (double)sim.frames_resimulated / sim.rollbacks : 0.0);
    printf("p0 x: %.3f   p1 x: %.3f\n", (double)sim.current.x[0] / FP_ONE, (double)sim.current.x[1] / FP_ONE);
    printf("checksum rollback: %08x  truth: %08x  %s\n",
           checksum(&sim.current), checksum(&truth),
           checksum(&sim.current) == checksum(&truth) ? "MATCH" : "DIVERGED");

    // we can actually compare the values here too, since we have both states
    for (int p=0; p<NUM_PLAYERS; p++){
        if (sim.current.x[p] != truth.x[p] || sim.current.vx[p] != truth.vx[p]){return 1;}
    }
    // still only one side rolls back. We don't handle missing inputs yet.
    return 0;
}

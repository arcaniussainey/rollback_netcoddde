# Rollback Netcode

This is a small example of implementing rollback for a game with 2 players. We'll simplify the game quite a bit for the sake of this, ie: the state of the game is just a few ints and we only need to account for delay on one of the players' inputs.

## Using The Project

```
gcc -o rollback rollback.c
./rollback
```

It plays 600 frames with a 5 frame delay on the remote player's inputs, then compares the result against a run which had every input on time.

## Making The Project

Consider player 2 giving us an input at frame N, which we won't receive until frame N+5. We could delay the game by 5 frames (not particularly nice for either player), or we could continue executing the game under an assumption about what player 2 is doing. For now we'll assume their input hasn't changed.

What do we need to be able to go back and correct our assumption? If we retain the state from the START of each frame, then we can replace our current state with the state from the first frame we were wrong about, and simulate all the frames following it with the corrected input. We need to do this before we draw the next frame. This doesn't necessarily mean the player won't notice a correction.

For that to work, the game must be deterministic: same state and inputs, same result, always, including on a different machine. So the first decision is the representation. Floats are out (rounding can differ between machines), so positions are 16.16 fixed point integers, and the state is a plain struct we can copy around by assignment. A ring buffer holds recent states and the inputs we used to produce them.

The check at the end is cheap: hash the final state from the rollback run, hash the state from a run that had all inputs on time, and they should be the same number.

### Possible Improvements

- A real network. Both "players" come from a function, so the remote side never actually guesses.
- Both peers rolling back, and what to do when the packets arrive out of order or don't arrive.
- Detecting desyncs when they do happen. Exchanging checksums every few frames is the usual approach.
- Anything bigger than two integers per player. Copying the whole state every frame gets expensive fast, so a real game has to think about what actually needs saving.


The simulated delay now varies between 1 and 5 frames. Each retained input has a flag telling us whether it was received or guessed. When an input comes in we change subsequent guesses up until the next confirmed input, then resimulate. This still assumes reliable delivery within the retained history. The checksum uses explicit byte order rather than the in-memory representation of the struct.

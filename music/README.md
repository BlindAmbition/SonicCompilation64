# Music

| File     | What it is                                                                                      | Without it                              |
|----------|-------------------------------------------------------------------------------------------------|-----------------------------------------|
| `title`  | the tune of the title screen                                                                    | a tune of Sonic 2 plays                 |
| `menu`   | the tune of the game select screen                                                              | the tune from the 3-in-1 cartridge plays |
| `accept` | the sound for Start on the title screen and for going back to the game select screen            | no sound                                |

None of them is part of this repository, and Git ignores what you add. MP3, WAV, OGG and FLAC files work, for instance `title.mp3`.

A tune repeats as a whole, unless a text file `title.loop` or `menu.loop` gives the start and the end of the part that repeats,
in seconds: `35.19 175.99`.

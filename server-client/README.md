# server-client

For compilation and execution, type in the shell prompt (`$` is the promt symbol):

    $ gcc -pthread client.c -o client.exe
    $ gcc -pthread server.c -o server.exe

Run server and client in two different terminals:

Terminal 1 (server):

    $ ./server.exe

Terminal 2 (client):

    $ ./client.exe

## Placeholder protocol (until you paste the freeRTOS bit format)

- Client sends **1 setup byte** to server every time you type a value and press ENTER.
  - Input is interpreted as **hex** if it starts with `0x` (e.g. `0x2A`), otherwise as **decimal** (e.g. `42`).
  - Only the least significant 8 bits are sent.
- Server sends **1 output byte** to client every time you press ENTER in the server terminal.
  - Output byte is currently a simple placeholder: `output = last_setup_byte + press_counter`.
  - This is where you will later implement the *real FSM output encoding*.

## Continuous mode (placeholder)

Until the real freeRTOS bit format is known, continuous mode is implemented with this **temporary mapping**:

- setup byte **bit7 (0x80)**: 1 = continuous ON, 0 = continuous OFF
- setup byte **bits0..6**: period in **100ms steps** (1..127)

Examples:
- `0x00` -> continuous OFF (manual ENTER sending only)
- `0x8A` -> continuous ON, period = 10*100ms = **1000ms**
- `0x85` -> continuous ON, period = 5*100ms = **500ms**

## Quit

- Client: type `q` and press ENTER to exit.
- Server: press `Ctrl+C` to stop.

## Quick manual test checklist (what to document in your lab protocol)

1. Start `server.exe` in terminal #1.
2. Start `client.exe` in terminal #2.
3. In the client:
   - Send a few setup bytes, e.g. `10`, `0x2A`, `255`.
   - Verify the server prints `received setup byte: ...`.
4. In the server:
   - Press ENTER multiple times.
   - Verify the client prints `received output: ...` for each ENTER.
5. Quit:
   - In the client type `q` + ENTER.
   - Verify the server reports client disconnected.

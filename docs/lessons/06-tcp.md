# Lesson 6: Connections

Web pages, `apk` and `ssh` work now. They all use **TCP**. UDP sends single messages, and some may get lost. TCP is a connection: a stream of bytes in each direction, where everything arrives, and in order.

## How to keep that promise

The network below still loses packets, so TCP has four ideas:

| Idea | How it works |
|---|---|
| **Numbers** | Every byte has a number. If a packet comes twice, or one is missing, the receiver notices |
| **Confirmations** | The receiver answers with the number that it expects next. That's called ACK |
| **Sending again** | The sender keeps a copy until the confirmation comes. If it doesn't, it sends the bytes again |
| **Room** | Each side says how many more bytes it can take. So a fast computer doesn't drown a slow one. That's called the window |

A connection starts with three packets, so both sides know the first number of the other one:

| Who | Packet | Meaning |
|---|---|---|
| Guest | SYN | Let's talk. My first number is this one |
| We | SYN + ACK | Fine, and mine is this one |
| Guest | ACK | I got it |

At the end, each side sends FIN: "I won't send more". If something is wrong, a RST ends the connection at once. `Connection refused` is a RST.

## Two connections and two pipes

The guest believes that it talks to a server far away. In fact, its connection ends in our program, and Windows makes another one to the real server:

```
guest  <-- TCP, tcp.c -->  two pipes  <-- TCP, Windows -->  server
```

[tcp.c](../../vm/tcp.c) does everything in the table above, but only for the guest. [nat_tcp.c](../../vm/nat_tcp.c) moves bytes between the pipes and a socket. If the server is slow, the pipe fills up. Then we tell the guest that there is no more room, and it waits.

We only tell the guest "fine" when the real server has accepted. If it doesn't accept, the guest gets a RST. That way, errors in the guest are the true ones.

## ssh

`ssh` gives you a shell on another computer. Everything that it sends is encrypted, so our program moves the bytes without being able to read them. The first time, it shows the server's fingerprint and asks if you trust it.

## Try it

```powershell
.\build\vm.exe .\linux\vmlinuz-virt .\build\initramfs.cpio
```

| Type this | To see |
|---|---|
| `wget -q -O - https://example.com` | A web page, as text |
| `apk add nano` | Alpine downloads and installs an editor. Without a disk, it's gone when you close the VM |
| `ssh user@server` | A shell on another computer. Leave it with `exit` |
| `sleep 5 \| nc example.com 80 &` and then `netstat -tn` | The guest's connections. `nc` opens one and says nothing for 5 seconds |

The guest can also use a server on your own PC, if you allow that port:

```powershell
.\build\vm.exe --share-port 8000 .\linux\vmlinuz-virt .\build\initramfs.cpio
```

Then 10.0.2.2:8000 in the guest is port 8000 of your PC.

Then change something: in `tcp.h`, write `5000` as `TCP_PIPE_SIZE`, run `.\build.ps1`, and time a download with `time wget -O /dev/null` and an address. Was the pipe important? Put it back afterwards.

## What comes next

Stage 3 ends here. In stage 4, the VM gets a BIOS, disks and a window with a screen.

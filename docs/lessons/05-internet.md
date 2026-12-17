# Lesson 5: Addresses and names

Linux can now find the address of a name such as `example.com`. For that, its packets leave the PC for the first time.

## UDP: one envelope more

An IP address says which computer a packet goes to. But many programs share a computer, so each one also has a number, its **port**. UDP is a small envelope inside IP that adds two ports, and nothing else. It doesn't promise that the data arrives. If there's no answer, the program asks again.

These ports have nothing to do with the ports of devices from lesson 2. They only share the name.

## DHCP: "who am I?"

Until now, `initramfs/init` gave the address 10.0.2.15 to the guest. Real networks do it the other way round: the computer asks, and the network answers. That's **DHCP**.

| Who | Message | Meaning |
|---|---|---|
| Guest | DISCOVER | Does anyone here give addresses? |
| We | OFFER | You can have 10.0.2.15 |
| Guest | REQUEST | I'd like that one, please |
| We | ACK | It's yours |

Our answer also says who the gateway is and who knows the names. Both are 10.0.2.2, our program. See [dhcp.c](../../vm/dhcp.c).

## NAT: two conversations instead of one

Nobody on the internet knows 10.0.2.15, so an answer to it would never arrive. The solution is **NAT**:

1. The guest sends a packet to some computer.
2. We take the data out, open a **socket** (Windows's end of a network conversation) and send the same data.
3. The answer comes to our socket. We remember which conversation of the guest it belongs to.
4. We put the data in a new packet that seems to come from that computer.

Your router at home does the same for all the devices in your house. See [nat.c](../../vm/nat.c).

An answer can come at any moment, even while the CPU is running the guest. So a thread of Windows waits for it. It only leaves a note and stops the guest, and the main loop does the rest. The keyboard works in the same way.

The guest can't use this to reach 127.0.0.1, which is private to Windows. See `is_outside` in [network.c](../../vm/network.c).

## DNS: the names

Computers only use numbers. **DNS** servers know the number of each name. When the guest asks 10.0.2.2, we pass the question to the DNS server that Windows uses. We don't even read it.

## Try it

```powershell
.\build\vm.exe .\linux\vmlinuz-virt .\build\initramfs.cpio
```

| Type this                       | To see                                                                   |
| ------------------------------- | ------------------------------------------------------------------------ |
| `nslookup example.com`          | The addresses of a name. The long ones with `:` are IPv6, the newer kind |
| `cat /etc/resolv.conf`          | Who Linux asks for names. DHCP wrote it                                  |
| `ip route`                      | The line `default`: everything that isn't in 10.0.2 goes to the gateway  |
| `udhcpc -i eth0 -q`             | The DHCP conversation                                                    |
| `ntpd -d -n -q -p pool.ntp.org` | A clock on the internet, asked with UDP. It corrects the guest's clock   |

Then change something: in `network.h`, the last two digits of `GUEST_IP` are the 15 of 10.0.2.15, in hexadecimal. Write `0x0A000214`, run `.\build.ps1`, and look at `ip addr`. The guest takes the new address, and nothing inside Linux changed. Put it back afterwards, because the tests expect 15.

## What comes next

`ping example.com` finds the address, but nobody answers: only UDP leaves the PC. Web pages, `apk` and `ssh` need **TCP**, which does promise that everything arrives, and in order.

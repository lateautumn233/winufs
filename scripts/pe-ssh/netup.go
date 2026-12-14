// Bring the KDNET link up for SSH without waiting for DHCP: give the adapter a fixed link-local address
// (default 169.254.3.5/16, DAD off) and wait until TCP 22 can bind on it. If that fails, fall back to the
// address the stack routes to the debug host (the old APIPA path of ip.go). Writes X:\pe-ip.txt.
//
//	netup.exe [ADDRESS]
package main

import (
	"fmt"
	"net"
	"os"
	"os/exec"
	"strings"
	"time"
)

const host = "169.254.3.4"

func linkAdapter() *net.Interface {
	ifs, _ := net.Interfaces()
	var first *net.Interface
	for i := range ifs {
		it := &ifs[i]
		if it.Flags&net.FlagUp == 0 || it.Flags&net.FlagLoopback != 0 {
			continue
		}
		if first == nil {
			first = it
		}
		addrs, _ := it.Addrs()
		for _, a := range addrs {
			if n, ok := a.(*net.IPNet); ok && n.IP.To4() != nil && n.IP.IsLinkLocalUnicast() {
				return it
			}
		}
	}
	return first
}

func netsh(args ...string) {
	out, err := exec.Command("netsh", args...).CombinedOutput()
	fmt.Printf("netsh %s: %v %s\n", strings.Join(args, " "), err, strings.TrimSpace(string(out)))
}

func canListen(ip string) bool {
	l, err := net.Listen("tcp4", ip+":22")
	if err != nil {
		return false
	}
	l.Close()
	return true
}

func done(ip string, start time.Time) {
	fmt.Printf("WinPE %s after %.1fs\n", ip, time.Since(start).Seconds())
	if err := os.WriteFile("X:/pe-ip.txt", []byte(ip+"\r\n"), 0600); err != nil {
		panic(err)
	}
	os.Exit(0)
}

func main() {
	start := time.Now()
	want := "169.254.3.5"
	if len(os.Args) > 1 {
		want = os.Args[1]
	}
	var it *net.Interface
	for i := 0; i < 40 && it == nil; i++ {
		if it = linkAdapter(); it == nil {
			time.Sleep(250 * time.Millisecond)
		}
	}
	if it != nil {
		fmt.Printf("adapter %q index %d after %.1fs\n", it.Name, it.Index, time.Since(start).Seconds())
		netsh("interface", "ipv4", "set", "interface", "interface="+it.Name, "dadtransmits=0", "store=active")
		netsh("interface", "ipv4", "set", "address", "name="+it.Name, "source=static", "address="+want,
			"mask=255.255.0.0", "store=active")
		for i := 0; i < 60; i++ {
			if canListen(want) {
				done(want, start)
			}
			time.Sleep(250 * time.Millisecond)
		}
		fmt.Println("static address not usable, falling back")
	}
	for i := 0; i < 90; i++ {
		if c, err := net.Dial("udp4", host+":50000"); err == nil {
			ip := c.LocalAddr().(*net.UDPAddr).IP.String()
			c.Close()
			if strings.HasPrefix(ip, "169.254.") && canListen(ip) {
				done(ip, start)
			}
		}
		time.Sleep(time.Second)
	}
	os.Exit(1)
}

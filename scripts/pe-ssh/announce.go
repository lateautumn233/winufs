// Report a ready SSH listener to the dedicated KDNET host.
package main

import (
	"fmt"
	"net"
	"os"
	"time"
)

func main() {
	if len(os.Args) != 2 {
		os.Exit(2)
	}
	ip := net.ParseIP(os.Args[1])
	if ip.To4() == nil || !ip.IsLinkLocalUnicast() {
		os.Exit(2)
	}
	host := &net.UDPAddr{IP: net.IPv4(169, 254, 3, 4), Port: 50052}
	for i := 0; i < 30; i++ {
		conn, err := net.DialTimeout("tcp4", net.JoinHostPort(ip.String(), "22"), time.Second)
		if err == nil {
			conn.Close()
			break
		}
		if i == 29 {
			os.Exit(1)
		}
		time.Sleep(time.Second)
	}
	c, err := net.DialUDP("udp4", &net.UDPAddr{IP: ip}, host)
	if err != nil {
		fmt.Println(err)
		os.Exit(1)
	}
	defer c.Close()
	for i := 0; i < 90; i++ {
		if _, err := c.Write([]byte("warsaw-pe-ssh-v1")); err != nil {
			fmt.Println(err)
		}
		time.Sleep(2 * time.Second)
	}
}

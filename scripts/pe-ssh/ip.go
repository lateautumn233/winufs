package main

import (
	"fmt"
	"net"
	"os"
	"strings"
	"time"
)

func main() {
	for i := 0; i < 90; i++ {
		c, e := net.Dial("udp4", "169.254.3.4:50000")
		if e == nil {
			ip := c.LocalAddr().(*net.UDPAddr).IP.String()
			c.Close()
			if strings.HasPrefix(ip, "169.254.") {
				l, e := net.Listen("tcp4", ip+":22")
				if e == nil {
					l.Close()
					fmt.Println("WinPE", ip)
					if err := os.WriteFile("X:/pe-ip.txt", []byte(ip+"\r\n"), 0600); err != nil {
						panic(err)
					}
					return
				}
				fmt.Println(e)
			}
		}
		time.Sleep(time.Second)
	}
	os.Exit(1)
}

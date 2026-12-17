// ttcb_logger.cpp
//
// Serial console and parameter logger for the TTCB (HiDRa trigger board).
//
// - Shows on the terminal everything the board prints.
// - Sends to the board the commands typed on the keyboard (T, D, S).
// - Appends every line that starts with "LOG;" to a text file,
//   preceded by the PC date and time.
//
// Build:  g++ -std=c++17 -Wall -O2 ttcb_logger.cpp -o ttcb_logger
// Usage:  ./ttcb_logger <serial port> [log file]
//         e.g. ./ttcb_logger /dev/cu.usbmodem13101 ttcb_log.txt   (macOS)
//              ./ttcb_logger /dev/ttyACM0 ttcb_log.txt            (Linux)
// Quit:   type "quit", or Ctrl-D, or Ctrl-C

#include <iostream>     // std::cout, std::cerr: terminal output
#include <fstream>      // std::ofstream: log file
#include <string>       // std::string: text that grows and shrinks
#include <ctime>        // std::time, std::localtime, std::strftime: date and time
#include <fcntl.h>      // open(), O_RDWR, O_NOCTTY
#include <unistd.h>     // read(), write(), close(), STDIN_FILENO
#include <termios.h>    // serial port settings (speed, raw mode)
#include <poll.h>       // poll(): wait on keyboard and board at the same time
#include <sys/ioctl.h>  // ioctl(), TIOCEXCL: exclusive access to the port
#include <cerrno>       // errno: number of the last system error
#include <cstring>      
// std::strerror(): error number -> readable text

// Current local date and time, e.g. 2026-12-08T15:04:05+0100
std::string timestamp() {
	std::time_t now = std::time(nullptr);           // seconds since 1 Jan 1970
	std::tm* local = std::localtime(&now);          // -> year, month, day, h, m, s (local time zone)
	char text[32];
	// %Y-%m-%d date, T separator, %H:%M:%S time, %z time zone (+0100 / +0200)
	std::strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%S%z", local);
	return text;                                    // converted to std::string
}

int main(int argc, char* argv[]) {
	std::cout << "TTCB logger\n";

	// ---- Command line arguments -------------------------------------------
	// argv[0] = program name, argv[1] = serial port, argv[2] = log file (optional)
	if (argc < 2) {
		std::cerr << "Usage: " << argv[0] << " <serial port> [log file]\n";
		return 1;                                   // non-zero = error
	}
	const char* port = argv[1];
	const char* logPath = (argc > 2) ? argv[2] : "ttcb_log.txt";

	// ---- Open the serial port ---------------------------------------------
	// O_RDWR: read and write. O_NOCTTY: the port must not become the
	// controlling terminal of the program (bytes from the board cannot act as Ctrl-C).
	// Opening the port resets the Arduino (about 2 s before it answers).
	int fd = open(port, O_RDWR | O_NOCTTY);         // fd = file descriptor of the port
	if (fd < 0) {
		// errno says why it failed, strerror turns it into text
		std::cerr << "Cannot open " << port << ": " << std::strerror(errno) << "\n";
		return 1;
	}
	std::cout << "Port " << port << " open, fd = " << fd << "\n";

	// Exclusive access: no other program can open the port while we use it
	if (ioctl(fd, TIOCEXCL) < 0) {
		std::cerr << "Warning: no exclusive access: " << std::strerror(errno) << "\n";
	}

	// ---- Configure the serial port ----------------------------------------
	// Read the current settings, change what we need, write them back.
	termios tio;
	if (tcgetattr(fd, &tio) < 0) {
		std::cerr << "tcgetattr: " << std::strerror(errno) << "\n";
		close(fd);
		return 1;
	}
	cfmakeraw(&tio);                     // raw mode: bytes passed as they are 
	cfsetspeed(&tio, B115200);           // same speed as SERIAL_BAUD in config.h
	tio.c_cflag |= (CLOCAL | CREAD);     // ignore modem lines, enable the receiver
	tio.c_cc[VMIN] = 1;                  // read() returns as soon as at least 1 byte is available...
	tio.c_cc[VTIME] = 0;                 // ...with no timeout (waiting is done by poll)
	if (tcsetattr(fd, TCSANOW, &tio) < 0) {   // apply now
		std::cerr << "tcsetattr: " << std::strerror(errno) << "\n";
		close(fd);
		return 1;
	}
	std::cout << "Port configured: 115200 baud, raw mode\n";

	// ---- Open the log file ------------------------------------------------
	// std::ios::app = append: new lines are added at the end, nothing is erased.
	// The file is created if it does not exist.
	std::ofstream logFile(logPath, std::ios::app);
	if (!logFile) {
		std::cerr << "Cannot open log file " << logPath << "\n";
		close(fd);
		return 1;
	}
	std::cout << "Logging to " << logPath << "\n";

	// ---- Sources watched by poll() -----------------------------------------
	// fds[0] = keyboard (file descriptor 0), fds[1] = serial port.
	// POLLIN = "tell me when there is data to read".
	pollfd fds[2];
	fds[0].fd = STDIN_FILENO;
	fds[0].events = POLLIN;
	fds[1].fd = fd;
	fds[1].events = POLLIN;

	std::string pending;        // bytes received from the board, not yet a complete line
	char buf[256];              // buffer for each read() from the board
	bool boardReady = false;    // becomes true after the BOOT line (or after 3 s)
	std::cout << "Waiting for the board...\n";

	// ---- Main loop ---------------------------------------------------------
	while (true) {
		// Until the board is ready the keyboard is not read: what you type waits
		fds[0].events = boardReady ? POLLIN : 0;

		// Sleep until the keyboard or the board has data.
		// Timeout: 3000 ms while waiting for the board, then none (-1).
		// Returns the number of sources with data, 0 on timeout, -1 on error.
		int ready = poll(fds, 2, boardReady ? -1 : 3000);
		if (ready < 0) {
			std::cerr << "poll: " << std::strerror(errno) << "\n";
			break;
		}
		if (ready == 0) {
			// 3 s without the BOOT line: ask the board for its status
			std::cout << "No BOOT line received: asking the status (S)\n";
			if (write(fd, "S\n", 2) < 0) {
				std::cerr << "write: " << std::strerror(errno) << "\n";
				break;
			}
			boardReady = true;
			continue;                                   // back to poll()
		}

		// Keyboard: forward the typed line to the board
		// (the terminal delivers the whole line, '\n' included, when Enter is pressed)
		if (fds[0].revents & POLLIN) {
			char kbuf[128];
			ssize_t k = read(STDIN_FILENO, kbuf, sizeof(kbuf));
			if (k <= 0) break;                                    // Ctrl-D: end of input
			if (std::string(kbuf, k) == "quit\n") break;          // "quit": exit
			if (write(fd, kbuf, k) < 0) {                         // send to the board as typed
				std::cerr << "write: " << std::strerror(errno) << "\n";
				break;
			}
		}

		// Board: read, rebuild the lines, log the LOG lines
		// POLLHUP / POLLERR: the board was disconnected or the port has an error
		if (fds[1].revents & (POLLIN | POLLHUP | POLLERR)) {
			ssize_t n = read(fd, buf, sizeof(buf));
			if (n <= 0) {
				std::cerr << "Board disconnected\n";
				break;
			}

			// read() returns pieces of any length: collect them in 'pending'
			pending.append(buf, n);

			// Extract every complete line (ending with '\n') from 'pending'
			size_t pos;
			while ((pos = pending.find('\n')) != std::string::npos) {
				std::string line = pending.substr(0, pos);    // the line, without '\n'
				pending.erase(0, pos + 1);                    // remove line and '\n' from pending
				if (!line.empty() && line.back() == '\r') line.pop_back();   // remove '\r' (println sends "\r\n")

				std::cout << line << "\n";                    // show every line on the terminal

				// Lines starting with "LOG;" go to the file with date and time
				if (line.compare(0, 4, "LOG;") == 0) {
					// std::flush: written to disk immediately, nothing lost if the program stops
					logFile << timestamp() << ";" << line << "\n" << std::flush;
					// The BOOT line means the board has restarted and is ready for commands
					if (line.find(";EVENT=BOOT;") != std::string::npos) boardReady = true;
				}
			}

			// The menu prompt has no newline after it: show it now
			if (pending == "> ") {
				std::cout << "> " << std::flush;
				pending.clear();
			}
		}
	}

	// ---- Exit --------------------------------------------------------------
	close(fd);                  // release the port (the log file closes by itself)
	std::cout << "\nClosed.\n";
	return 0;
}

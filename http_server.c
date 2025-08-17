#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200112L
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <sys/wait.h>
#include <signal.h>

#define PORT "3491" // the port users will be connecting to

#define BACKLOG 10 // how many pending connections queue will hold

void sigchld_handler(int s) // handles all dead processes
{
	(void)s; // quiet unused variable warning

	// waitpid() might overwrite errno, so we save and restore it:
	int saved_errno = errno;

	while (waitpid(-1, NULL, WNOHANG) > 0)
		;

	errno = saved_errno;
}

// get sockaddr, IPv4 or IPv6:
void *get_in_addr(struct sockaddr *sa)
{
	if (sa->sa_family == AF_INET)
	{
		return &(((struct sockaddr_in *)sa)->sin_addr);
	}

	return &(((struct sockaddr_in6 *)sa)->sin6_addr);
}

// Extract path from "GET /path HTTP/1.1"
char *extract_path_from_request(char *buffer)
{
	// Find first space (after GET)
	char *start = strchr(buffer, ' ') + 1;
	// Find second space (before HTTP/1.1)
	char *end = strchr(start, ' ');

	int length = end - start;
	char *path = malloc(length + 1);
	strncpy(path, start, length);
	path[length] = '\0';
	return path;
}

// Check if file exists
int file_exists(char *filename)
{
	FILE *file = fopen(filename, "r");
	if (file)
	{
		fclose(file);
		return 1; // exists
	}
	return 0; // doesn't exist
}

// Send 404 response
void send_404(int socket)
{
	char *response = "HTTP/1.1 404 Not Found\r\n\r\nFile not found";
	send(socket, response, strlen(response), 0);
}

// Send file contents as HTTP response
void serve_file(int socket, char *filename) {
    FILE *file = fopen(filename, "r");
    if (file) {
        // Send HTTP headers
        char* headers = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n\r\n";
        send(socket, headers, strlen(headers), 0);
        
        // Send file contents
        char buffer[1024];
        size_t bytes_read;
        while ((bytes_read = fread(buffer, 1, sizeof(buffer), file)) > 0) {
            send(socket, buffer, bytes_read, 0);
        }
        fclose(file);
    } else {
        // File doesn't exist - send 404
        send_404(socket);
    }
}



int main(void)
{
	// listen on sockfd, new connection on new_fd
	int sockfd, new_fd;
	struct addrinfo hints, *servinfo, *p;
	struct sockaddr_storage their_addr; // connector's address info
	socklen_t sin_size;
	struct sigaction sa;
	int yes = 1;
	char s[INET6_ADDRSTRLEN];
	int rv;

	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE; // use my IP

	if ((rv = getaddrinfo(NULL, PORT, &hints, &servinfo)) != 0)
	{
		fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(rv));
		return 1;
	}

	// loop through all the results and bind to the first we can
	for (p = servinfo; p != NULL; p = p->ai_next)
	{
		if ((sockfd = socket(p->ai_family, p->ai_socktype,
							 p->ai_protocol)) == -1)
		{
			perror("server: socket");
			continue;
		}

		if (setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &yes,
					   sizeof(int)) == -1)
		{
			perror("setsockopt");
			exit(1);
		}

		if (bind(sockfd, p->ai_addr, p->ai_addrlen) == -1)
		{
			close(sockfd);
			perror("server: bind");
			continue;
		}

		break;
	}

	freeaddrinfo(servinfo); // all done with this structure

	if (p == NULL)
	{
		fprintf(stderr, "server: failed to bind\n");
		exit(1);
	}

	if (listen(sockfd, BACKLOG) == -1)
	{
		perror("listen");
		exit(1);
	}

	sa.sa_handler = sigchld_handler; // reap all dead processes
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = SA_RESTART;
	if (sigaction(SIGCHLD, &sa, NULL) == -1)
	{
		perror("sigaction");
		exit(1);
	}

	printf("server: waiting for connections...\n");

	while (1)
	{ // main accept() loop - update here for new functionality
		sin_size = sizeof their_addr;
		new_fd = accept(sockfd, (struct sockaddr *)&their_addr,
						&sin_size);
		if (new_fd == -1)
		{
			perror("accept");
			continue;
		}

		inet_ntop(their_addr.ss_family,
				  get_in_addr((struct sockaddr *)&their_addr),
				  s, sizeof s);
		printf("server: got connection from %s\n", s);

		if (!fork())
		{
			char buffer[1024];
			recv(new_fd, buffer, sizeof(buffer), 0);

			// Parse: buffer contains "GET /hello.c HTTP/1.1\r\n..."
			char *path = extract_path_from_request(buffer); // Returns "/hello.c"

			// Remove leading slash
			char *filename = path + 1; // Now just "hello.c"

			// Check if file exists and serve it
			if (file_exists(filename))
			{
				serve_file(new_fd, filename); // Send contents of hello.c
			}
			else
			{
				send_404(new_fd);
			}

			close(new_fd);
			exit(0);
		}
		close(new_fd); // parent doesn't need this
	}

	return 0;
}
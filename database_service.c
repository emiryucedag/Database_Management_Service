// For strcasestr (a non-standard, but common extension)
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <string.h>
#include <strings.h> // For strcasestr

int main(int argc, char *argv[]) {
    // Stage 1: Manager process parses arguments and sets up the environment.
    if (argc != 5) {
        fprintf(stderr, "Usage: %s <input_file> <output_file> <num_of_workers> <keyword>\n", argv[0]);
        exit(EXIT_FAILURE);
    }

    const char *input_file = argv[1];
    const char *output_file = argv[2];
    int num_of_workers = atoi(argv[3]);
    const char *keyword = argv[4];

    // Open the input file to get a file descriptor.
    int fd = open(input_file, O_RDONLY);
    if (fd == -1) {
        perror("Failed to open input file");
        exit(EXIT_FAILURE);
    }

    // Get the size of the file to map it entirely into memory.
    struct stat sb;
    if (fstat(fd, &sb) == -1) {
        perror("Failed to get file size");
        close(fd);
        exit(EXIT_FAILURE);
    }
    off_t file_size = sb.st_size;

    // Map the input file into memory for efficient, direct access without read() calls.
    char *mapped_mem = mmap(NULL, file_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (mapped_mem == MAP_FAILED) {
        perror("mmap failed");
        close(fd);
        exit(EXIT_FAILURE);
    }
    
    // The file descriptor is no longer needed after mmap.
    close(fd);

    // Create a pipe for communication between extractor processes and the sorter process.
    // pipe_fd[0] is for reading, pipe_fd[1] is for writing.
    int pipe_fd[2];
    if (pipe(pipe_fd) == -1) {
        perror("Pipe creation failed");
        exit(EXIT_FAILURE);
    }

    // Stage 2: Create extractor worker processes to search the file in parallel.
    for (int i = 0; i < num_of_workers; i++) {
        pid_t pid = fork(); // Create a new child process (extractor).
        if (pid == -1) {
            perror("fork failed");
            exit(EXIT_FAILURE);
        }

        if (pid == 0) { // This block is executed only by the child (Extractor) process.
            close(pipe_fd[0]); // Extractor only writes to the pipe, so close the read end.
            
            // Calculate this extractor's chunk of the file to process.
            off_t chunk_size = file_size / num_of_workers;
            off_t start = i * chunk_size;
            off_t end = (i == num_of_workers - 1) ? file_size : (i + 1) * chunk_size;

            // Adjust start and end pointers to align with line breaks, preventing split lines.
            if (i > 0) {
                while (start < file_size && mapped_mem[start - 1] != '\n') {
                    start++;
                }
            }
            if (i < num_of_workers - 1) {
                while (end < file_size && mapped_mem[end - 1] != '\n') {
                    end++;
                }
            }

            // Iterate through the assigned memory chunk line by line.
            off_t current = start;
            while (current < end) {
                off_t line_start = current;
                off_t line_end = line_start;
                while (line_end < end && mapped_mem[line_end] != '\n') {
                    line_end++;
                }
                if (line_end < end) {
                    line_end++; // Include the newline character.
                }

                // Copy the line to a temporary buffer to use string functions like strstr.
                off_t line_len = line_end - line_start;
                char line_buffer[line_len + 1];
                memcpy(line_buffer, &mapped_mem[line_start], line_len);
                line_buffer[line_len] = '\0'; // Null-terminate the string.

                // If the keyword is found (case-insensitively), write the original line to the pipe.
                if (strcasestr(line_buffer, keyword) != NULL) {
                    write(pipe_fd[1], &mapped_mem[line_start], line_len);
                }
                current = line_end;
            }
            close(pipe_fd[1]); // Done writing, close the write end of the pipe.
            exit(EXIT_SUCCESS); // Extractor's job is done.
        }
    }

    // Manager process closes its copy of the pipe's write end.
    close(pipe_fd[1]);
    
    // Wait for all extractor processes to finish their tasks.
    for (int i = 0; i < num_of_workers; i++) {
        wait(NULL);
    }

    // Stage 3: Create a sorter process.
    pid_t sorter_pid = fork();
    if (sorter_pid == -1) {
        perror("Fork for sorter failed");
        exit(EXIT_FAILURE);
    }
    if (sorter_pid == 0) { // This block is executed only by the Sorter process.
        // Redirect standard input (stdin) to read from the pipe's read end.
        if (dup2(pipe_fd[0], STDIN_FILENO) == -1) {
            perror("dup2 (stdin) failed");
            exit(EXIT_FAILURE);
        }

        // Open the output file for writing.
        int out_fd = open(output_file, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (out_fd == -1) {
            perror("Failed to open output file");
            exit(EXIT_FAILURE);
        }
        // Redirect standard output (stdout) to write to the output file.
        if (dup2(out_fd, STDOUT_FILENO) == -1) {
            perror("dup2 (stdout) failed");
            exit(EXIT_FAILURE);
        }

        // Close original file descriptors after redirection.
        close(pipe_fd[0]);
        close(out_fd);
        
        // Prepare arguments for the sort command (sort by 5th column, numerically).
        char *args[] = {"sort", "-k", "5", "-n", NULL};
        
        // Replace the sorter process with the 'sort' command.
        execvp("sort", args);
        perror("execvp (sort) failed"); // This only runs if execvp fails.
        exit(EXIT_FAILURE);
    }
    // Manager process closes its copy of the pipe's read end.
    close(pipe_fd[0]);
    
    // Wait for the sorter process to finish.
    waitpid(sorter_pid, NULL, 0);

    // Stage 4: Create a reporter process.
    pid_t reporter_pid = fork();
    if (reporter_pid == -1) {
        perror("Fork for reporter failed");
        exit(EXIT_FAILURE);
    }
    if (reporter_pid == 0) { // This block is executed only by the Reporter process.
        // Open the result file for reading.
        int report_fd = open(output_file, O_RDONLY);
        if (report_fd == -1) {
            perror("Failed to open output file for reporter");
            exit(EXIT_FAILURE);
        }

        // Redirect standard input to read from the output file.
        if (dup2(report_fd, STDIN_FILENO) == -1) {
            perror("dup2 (stdin for wc) failed");
            exit(EXIT_FAILURE);
        }
        
        close(report_fd);

        // Prepare arguments for wc command (count lines).
        char *args[] = {"wc", "-l", NULL};

        // Replace the reporter process with the 'wc' command.
        execvp("wc", args);
        perror("execvp (wc) failed"); // This only runs if execvp fails.
        exit(EXIT_FAILURE);
    }
    // Wait for the reporter process to finish.
    waitpid(reporter_pid, NULL, 0);

    // Final cleanup: unmap the memory region.
    munmap(mapped_mem, file_size);

    return 0;
}


# Database Management Service

This is a high-performance, multi-process program written in C that mimics a basic database management service. It uses fork for process management, mmap for efficient file reading, and pipe for inter-process communication.

The program operates in four stages:

Manager: The main process maps the input file into memory.

Extractors: Multiple worker processes (fork) search the file in memory for a given keyword in parallel. The search is case-insensitive.

Sorter: A sorter process (fork) reads the results from the extractors via a pipe, sorts them numerically based on the 5th column (execvp sort), and writes them to an output file.

Reporter: A final reporter process (fork) counts the total number of result lines (execvp wc -l) and prints the count to the terminal.

## How to Compile

A Makefile is provided. To compile the program, simply run:

make


This will create an executable file named database_service.

## How to Run

The program requires four arguments to run:

./database_service <input_file> <output_file> <num_of_workers> <keyword>


Arguments

<input_file>: The path to the data file to be processed (e.g., database_records.txt).

<output_file>: The name of the file where the sorted results will be saved (e.g., results.txt).

<num_of_workers>: The number of extractor processes to use for parallel searching (e.g., 4).

<keyword>: The search term to look for in the input file (e.g., "Operating-Systems").

Example

./database_service database_records.txt results.txt 4 "Operating-Systems"

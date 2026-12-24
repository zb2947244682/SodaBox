#include "soda_file.h"
#include <iostream>
int wmain(int argc, wchar_t** argv) {
    if (argc != 3)
        return 1;
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data))
        return 2;
    sodaFile::Offer job("127.0.0.1", std::wstring(argv[1]) == L"D", argv[2]);
    std::cout << job.code << std::endl;
    job.serve();
    return job.status == 2 ? 0 : 3;
}

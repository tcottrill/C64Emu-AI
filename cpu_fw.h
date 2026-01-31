#pragma once
//#include "deftypes.h"


struct MemoryWriteByte
{
	unsigned int lowAddr;
	unsigned int highAddr;
	void(*memoryCall)(unsigned int, unsigned char, struct MemoryWriteByte*);
	void* pUserArea;
};

struct MemoryReadByte
{
	unsigned int lowAddr;
	unsigned int highAddr;
	unsigned char(*memoryCall)(unsigned int, struct MemoryReadByte*);
	void* pUserArea;
};

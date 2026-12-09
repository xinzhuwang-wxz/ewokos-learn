/*
 *   This file is part of nes_emu.
 *   Copyright (c) 2019 Franz Flasch.
 *
 *   nes_emu is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   nes_emu is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with nes_emu.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "InfoNES.h"
#include "InfoNES_System.h"

/* Read ROM image file */
int InfoNES_ReadRom( const char *pszFileName ){
  InfoNES_ReleaseRom();

  FILE *fp = fopen(pszFileName,"rb");
  if(fp==NULL) return -1;

  if(fread( &NesHeader, 1, sizeof NesHeader, fp ) != sizeof NesHeader ||
      memcmp( NesHeader.byID, "NES\x1a", 4 )!=0){
    fclose( fp );
    return -1;
  }
  /* Clear SRAM */
  memset( SRAM, 0, SRAM_SIZE );

  /* If trainer presents Read Triner at 0x7000-0x71ff */
  if(NesHeader.byInfo1 & 4 && fread( &SRAM[ 0x1000 ], 1, 512, fp ) != 512){
    fclose( fp );
    InfoNES_ReleaseRom();
    return -1;
  }

  size_t rom_size = NesHeader.byRomSize * 0x4000;
  if(rom_size>0){
    /* Allocate Memory for ROM Image */
    ROM = (BYTE *)malloc( rom_size );
    if(ROM==NULL || fread( ROM, 1, rom_size, fp ) != rom_size){
      fclose( fp );
      InfoNES_ReleaseRom();
      return -1;
    }
  }

  size_t vrom_size = NesHeader.byVRomSize * 0x2000;
  if(vrom_size>0){
    /* Allocate Memory for VROM Image */
    VROM = (BYTE *)malloc( vrom_size );
    if(VROM==NULL || fread( VROM, 1, vrom_size, fp ) != vrom_size){
      fclose( fp );
      InfoNES_ReleaseRom();
      return -1;
    }
  }

  fclose( fp );
  return 0;
}

/* Release a memory for ROM */
void InfoNES_ReleaseRom(){
  free( ROM );
  ROM = NULL;
  free( VROM );
  VROM = NULL;
}

/* Independently render the raw, unrotated hardware layout, then compare the
 * complete upright frame. No translated game routine supplies expectations.
 * Layout authority: MAME pacman.cpp gfx layouts and pacman_v.cpp; source links
 * and the original code/asset provenance are documented in the arcade README. */
#define ARCADE_HOST_NO_MAIN
#include "../host.c"

static uint8_t actual[ARCADE_WIDTH * ARCADE_HEIGHT * 4];
static uint8_t expected[ARCADE_WIDTH * ARCADE_HEIGHT * 4];
static uint8_t unrotated[288 * 224];
static uint32_t seed = 0x84aa91c7u;
static uint8_t random_byte(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return (uint8_t)seed; }

static uint8_t raw_pixel(const uint8_t *bytes,unsigned bit)
{
    /* MAME bit offsets count from the high bit, with plane0 the high pen bit. */
    unsigned a=(bytes[bit/8]>>(7-bit%8))&1;
    bit+=4;
    return (uint8_t)(a*2+((bytes[bit/8]>>(7-bit%8))&1));
}
static void reference_frame(void)
{
    unsigned row,col,x,y;
    int i,wrap;
    static const unsigned tile_x[]={64,65,66,67,0,1,2,3};
    static const unsigned sprite_x[]={64,65,66,67,128,129,130,131,192,193,194,195,0,1,2,3};
    for(row=0;row<28;++row)for(col=0;col<36;++col){
        unsigned r=row+2,c=(col+62)%64;
        unsigned address=c>=32?r+(c%32)*32:c+r*32;
        uint8_t tile=ARCADE_VIDEO_READ((uint16_t)(0x4000+address));
        unsigned color=ARCADE_COLOR_READ((uint16_t)(0x4400+address))%32;
        for(y=0;y<8;++y)for(x=0;x<8;++x){
            uint8_t pen=raw_pixel(asset_tiles+tile*16,tile_x[x]+y*8);
            unsigned index=(row*8+y)*288+col*8+x;
            if(arcade_game.flip_screen%2)index=sizeof unrotated-1-index;
            unrotated[index]=asset_palette[color*4+pen]%16;
        }
    }
    for(i=5;i>=0;--i){
        unsigned attributes=arcade_sprite_output[i].image,color=arcade_sprite_output[i].color%32;
        int sx=272-arcade_sprite_output_pixel[i].column;
        int sy=arcade_sprite_output_pixel[i].row-31+(i<2);
        for(wrap=0;wrap<2;++wrap)for(y=0;y<16;++y)for(x=0;x<16;++x){
            int tx=sx+(int)x-256*wrap,ty=sy+(int)y;
            unsigned rx=(attributes%2)?15-x:x,ry=(attributes&2)?15-y:y;
            unsigned bit=sprite_x[rx]+(ry%8)*8+(ry>=8?256:0);
            uint8_t pen=raw_pixel(asset_sprites+(attributes/4)*64,bit);
            uint8_t physical=asset_palette[color*4+pen]%16;
            if(tx>=16&&tx<272&&ty>=0&&ty<224&&physical)unrotated[(unsigned)ty*288+(unsigned)tx]=physical;
        }
    }
    for(y=0;y<288;++y)for(x=0;x<224;++x){
        uint8_t rgb=asset_hwcolors[unrotated[(223-x)*288+y]];
        unsigned index=(y*224+x)*4;
        expected[index]=(uint8_t)(33*((rgb>>0)&1)+71*((rgb>>1)&1)+151*((rgb>>2)&1));
        expected[index+1]=(uint8_t)(33*((rgb>>3)&1)+71*((rgb>>4)&1)+151*((rgb>>5)&1));
        expected[index+2]=(uint8_t)(71*((rgb>>6)&1)+151*((rgb>>7)&1));
        expected[index+3]=255;
    }
}
int main(void)
{
    unsigned n,i,flip;
    for(n=0;n<512;++n){
        for(i=0;i<1024;++i){ARCADE_VIDEO_WRITE((uint16_t)(0x4000+i),random_byte());ARCADE_COLOR_WRITE((uint16_t)(0x4400+i),random_byte());}
        for(i=0;i<6;++i){
            arcade_sprite_output[i].image=(uint8_t)(n+i*37);
            arcade_sprite_output[i].color=(uint8_t)(n+i*5);
            arcade_sprite_output_pixel[i].row=n<256?(uint8_t)n:random_byte();
            arcade_sprite_output_pixel[i].column=n<256?(uint8_t)(255-n):random_byte();
        }
        for(flip=0;flip<2;++flip){
        arcade_game.flip_screen=(uint8_t)flip;
        reference_frame();arcade_host_render(actual);
        if(memcmp(actual,expected,sizeof actual)!=0){
            for(i=0;i<sizeof actual;++i)if(actual[i]!=expected[i]){fprintf(stderr,"render case%u pixel(%u,%u) channel%u: %u != %u\n",n,(i/4)%224,(i/4)/224,i%4,actual[i],expected[i]);break;}
            return 1;
        }
        }
    }
    puts("PASS: 1024 complete rendered frames match independent raw bit layouts, palette, placement, flips, priority, clipping, wrap and cocktail background reversal");
    return 0;
}

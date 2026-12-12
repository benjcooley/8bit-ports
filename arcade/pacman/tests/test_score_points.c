/* Independent numeric checks supplement the original-instruction scoring
 * oracle after the hash-proved table correction. Decimal arithmetic is used
 * only by this host test, never by production scoring or rendering. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "../pacman_arcade.c"
static void require(int ok,const char *message){if(!ok){fprintf(stderr,"score points: %s\n",message);exit(1);}}
static void pack(uint8_t out[3],unsigned value){unsigned i;for(i=0;i<3;++i){out[i]=(uint8_t)(value%10);value/=10;out[i]|=(uint8_t)((value%10)*16);value/=10;}}
static unsigned unpack(const uint8_t in[3]){unsigned value=0,i;for(i=3;i>0;--i){value=value*10+(in[i-1]>>4);value=value*10+(in[i-1]&15);}return value;}
int main(void)
{
    static const unsigned awards[]={10,50,200,400,800,1600,100,300,500,700,1000,2000,3000,5000};
    static const unsigned starts[]={0,90,990,9990,99990,100000,999900,999990,999999};
    unsigned player,index,n,cases=0;
    for(player=0;player<2;++player)for(index=0;index<14;++index)for(n=0;n<sizeof starts/sizeof starts[0];++n){
        unsigned before=starts[n],after=(before+awards[index])%1000000u;
        memset(&arcade_game,0,sizeof arcade_game);arcade_game.game_mode=3;arcade_game.current_player=(uint8_t)player;arcade_game.bonus_threshold=0x10;
        arcade_game.scores[player].extra_life=1;arcade_game.lives=3;arcade_game.displayed_lives=2;
        pack(arcade_game.scores[player].digits,before);pack(arcade_game.scores[1-player].digits,555550);pack(arcade_game.high_score,before);
        require(arcade_score((uint8_t)index)==ARCADE_SCORE_DONE,"supported award");
        require(unpack(arcade_game.scores[player].digits)==after,"actual point addition and six-digit wrap");
        require(unpack(arcade_game.scores[1-player].digits)==555550,"other player's score");
        require(unpack(arcade_game.high_score)==(after>before?after:before),"high score retained on wrap");
        require(arcade_game.lives==3&&arcade_game.displayed_lives==2,"already awarded life unchanged");++cases;
    }
    memset(&arcade_game,0,sizeof arcade_game);arcade_game.game_mode=3;arcade_game.bonus_threshold=0x10;arcade_game.lives=3;arcade_game.displayed_lives=2;
    pack(arcade_game.scores[0].digits,9990);(void)arcade_score(0);
    require(unpack(arcade_game.scores[0].digits)==10000&&arcade_game.lives==4&&arcade_game.displayed_lives==3,"bonus at10000points");
    (void)arcade_score(0);require(arcade_game.lives==4,"one-time bonus");
    memset(&arcade_game,0,sizeof arcade_game);arcade_game.game_mode=3;arcade_game.bonus_threshold=0x10;
    for(n=0;n<7;++n)(void)arcade_score(0);
    require(unpack(arcade_game.scores[0].digits)==70,"seven dots are70points");
    require(ARCADE_VIDEO_READ(0x43f8)==7&&ARCADE_VIDEO_READ(0x43f7)==0,"score display writes70without synthetic trailing zero");
    printf("PASS: %u numeric award/player/carry/wrap cases;10000-point bonus and visible70 regression\n",cases);
    return 0;
}

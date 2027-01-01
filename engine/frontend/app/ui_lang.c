// ui_lang.c — the interface's English -> portugues brasil strings (a missing key stays English).
//
// The table holds the interface's own words: the menus, the row names, the help lines, the prompts and the
// messages. It deliberately does not hold names from the games (characters, stages, games, consoles, devices)
// or anything the user typed: those are drawn as they are.
#include "ui_lang.h"

#include <stdbool.h>
#include <string.h>

typedef struct { const char *en, *pt; } UiStr;

static const UiStr kUi[] = {
    // the home / online / room screens
    { "START GAME (LOCAL)", "INICIAR JOGO (LOCAL)" },
    { "START GAME (ONLINE)", "INICIAR JOGO (ONLINE)" },
    { "HOST A ROOM", "HOSPEDAR SALA" },
    { "JOIN A ROOM", "ENTRAR NA SALA" },
    { "OPEN THE ROOM", "ABRIR A SALA" },
    { "START HOSTING", "INICIAR HOSPEDAGEM" },
    { "START NOW", "INICIAR AGORA" },
    { "JOIN", "ENTRAR" },
    { "ROOM", "SALA" },
    { "ROOM CODE", "CODIGO DA SALA" },
    { "CLOSE ROOM", "FECHAR SALA" },
    { "LEAVE ROOM", "SAIR DA SALA" },
    { "STOP GAME", "PARAR O JOGO" },
    { "RESUME", "RETOMAR" },
    { "TAKE A SEAT", "OCUPAR CADEIRA" },
    { "ROOM %s", "SALA %s" },
    { "ROOM %s  %s", "SALA %s  %s" },
    { "ROOM %s  SPECTATING%s", "SALA %s  ESPECTANDO%s" },
    { "SPECTATORS %d", "ESPECTADORES %d" },
    { "SPECTATORS %d / %d", "ESPECTADORES %d / %d" },
    { "PLAYERS %d / %d", "JOGADORES %d / %d" },
    { "P%d", "P%d" },
    { "S%d", "S%d" },
    { "P%d: %s", "P%d: %s" },
    { "KICK %s", "EXPULSAR %s" },
    { "JOINED", "ENTROU" },
    { "COULD NOT CONNECT", "NAO DEU PARA CONECTAR" },
    { "NOT CONNECTED", "NAO CONECTADO" },
    { "NOT IN A ROOM", "FORA DE UMA SALA" },
    { "NOT DURING A MATCH: LEAVE IT FIRST", "FORA DE PARTIDA: SAIA PRIMEIRO" },
    { "YOU ARE IN A ROOM: LEAVE IT FIRST", "VOCE ESTA EM UMA SALA: SAIA PRIMEIRO" },
    { "YOU ARE IN A ROOM: LEAVE IT TO HOST OR JOIN ANOTHER", "VOCE ESTA EM UMA SALA: SAIA PARA HOSPEDAR OU ENTRAR EM OUTRA" },
    { "ADD A GAME TO THE LIBRARY TO PLAY ON LAN", "ADICIONE UM JOGO A BIBLIOTECA PARA JOGAR EM REDE" },
    { "THIS COMPUTER IS THE ROOM: FRIENDS JOIN ITS ADDRESS", "ESTE COMPUTADOR E A SALA: AMIGOS ENTRAM PELO ENDERECO" },
    { "THE ADDRESS THE HOST'S ROOM SCREEN SHOWS (THE SAME KIND OF NETWORK AS YOURS)",
      "O ENDERECO QUE A TELA DA SALA DO HOST MOSTRA (O MESMO TIPO DE REDE DO SEU)" },
    { "BY THE HOST'S ADDRESS (LAN, VPN OR A FORWARDED PORT)", "PELO ENDERECO DO HOST (LAN, VPN OU PORTA ENCAMINHADA)" },
    { "THE PORT IS EMPTY", "A PORTA ESTA VAZIA" },
    { "THE PORT IS A NUMBER FROM 1024 TO 65535", "A PORTA TEM QUE SER UM NUMERO DE 1024 A 65535" },
    { "THE NEXT FREE ONE IS USED IF IT IS TAKEN", "A PROXIMA LIVRE E USADA SE OCUPADA" },
    { "PASSWORD (IF THE ROOM HAS ONE)", "SENHA (SE A SALA TIVER)" },
    { "PASSWORD (OPTIONAL)", "SENHA (OPCIONAL)" },
    { "THE ROOM HAS A PASSWORD: SHARE IT TOO", "A SALA TEM SENHA: COMPARTILHE TAMBEM" },
    { "INPUT DELAY", "ATRASO DE ENTRADA" },
    { "MAX PLAYERS", "MAXIMO DE JOGADORES" },
    { "MAX SPECTATORS", "MAXIMO DE ESPECTADORES" },
    { "WAITING FOR THE HOST TO START THE ROOM. ITS INPUT DELAY IS EVERYONE'S.",
      "ESPERANDO O HOST INICIAR A SALA. O ATRASO DE ENTRADA DELE E DE TODOS" },
    { "THE HOST SETS THESE: SHOWN AS THE ROOM HAS THEM", "O HOST DEFINE ISSO: MOSTRADO COMO A SALA TEM" },
    { "THE HOST'S, AT THE START", "DO HOST, NO INICIO" },
    { "A ROOM ALREADY PLAYING: YOU WATCH IT, THEN TAKE A SEAT AT ITS NEXT CHARACTER SELECT",
      "UMA SALA JA EM JOGO: VOCE ASSISTE, DEPOIS OCUPA UMA CADEIRA NA PROXIMA SELECAO" },
    { "A ROOM KEEPS ITS GAMES: LEAVE IT, THEN MAKE OR JOIN ONE AGAIN",
      "UMA SALA GUARDA SEUS JOGOS: SAIA, DEPOIS CRIE OU ENTRE EM OUTRA NOVAMENTE" },
    { "SENDING TO THE ROOM...", "ENVIANDO PARA A SALA..." },
    { "sent to the room", "enviado para a sala" },
    { "NOT WHILE A GAME IS BEING IMPORTED: WAIT FOR IT TO FINISH",
      "ENQUANTO UM JOGO E IMPORTADO: ESPERE ACABAR" },
    { "EVERY PLAYER SIMULATES THE WHOLE MATCH (ROLLBACK): THE ROOM ONLY FORWARDS INPUTS",
      "TODO JOGADOR SIMULA A PARTIDA INTEIRA (ROLLBACK): A SALA SO ENCAMINHA ENTRADAS" },

    { "MUSIC PLAYER", "REPRODUTOR DE MUSICA" },
    { "PLAYLIST", "PLAYLIST" },
    { "SONGS", "MUSICA" },
    { "PLAY", "TOCAR" },
    { "PAUSE", "PAUSAR" },
    { "PREV", "ANTERIOR" },
    { "NEXT", "PROXIMO" },
    { "STOP", "PARAR" },
    { " (NIGHT)", " (NOITE)" },
    { "THE SHELL'S SONG: ITS PLAYLISTS ARE data/menu_music.txt'S GROUPS",
      "A MUSICA DO SHELL: SUAS PLAYLISTS SAO OS GRUPOS DE data/menu_music.txt" },
    { "NO AUDIO IN THIS RUN", "SEM AUDIO NESTA EXECUCAO" },
    { "NO SONG IN data/menu_music.txt", "SEM MUSICA EM data/menu_music.txt" },
    { "THE SHELL'S MUSIC PLAYLIST IS OFF: ENABLE IT IN INTERFACE TO PLAY HERE",
      "A PLAYLIST DE MUSICA DO SHELL ESTA DESLIGADA: ATIVE-A NA INTERFACE PARA TOCAR AQUI" },
    { "PLAYING", "TOCANDO" },
    { "PAUSED", "PAUSADO" },
    { "NOTHING PLAYING", "NADA TOCANDO" },

    // the settings / chrome / devices
    { "SETTINGS", "CONFIGURACAO" },
    { "BACK", "VOLTAR" },
    { "QUIT", "SAIR" },
    { "RESET TO DEFAULTS", "REDEFINIR PADRAO" },
    { "SETTINGS RESET TO DEFAULTS", "CONFIGURACAO VOLTA AO PADRAO" },
    { "CONTROLS", "CONTROLES" },
    { "GAMES", "JOGOS" },
    { "THEMES", "TEMAS" },
    { "CREDITS", "CREDITOS" },
    { "STORAGE", "ARMAZENAMENTO" },
    { "IMPORT REPORTS", "RELATORIOS DE IMPORT" },
    { "DEVICE", "DISPOSITIVO" },
    { "DEVICES", "DISPOSITIVOS" },
    { "DEVICE  %s", "DISPOSITIVO  %s" },
    { "DEVICE %s", "DISPOSITIVO %s" },
    { "NO DEVICE", "SEM DISPOSITIVO" },
    { "NAME", "NOME" },
    { "NEW NAME", "NOVO NOME" },
    { "NEW", "NOVO" },
    { "DELETE", "EXCLUIR" },
    { "DEL", "EXCLUIR" },
    { "CONFIRM DELETE", "CONFIRMAR EXCLUSAO" },
    { "DELETE %s?", "EXCLUIR %s?" },
    { "CANCEL", "CANCELAR" },
    { "DISCARD", "DESCARTAR" },
    { "DONE", "CONCLUIR" },
    { "SAVE", "SALVAR" },
    { "SAVE A REPORT", "SALVAR UM RELATORIO" },
    { "SAVE ANOTHER", "SALVAR OUTRA" },
    { "CHANGES DISCARDED", "MUDANCAS DESCARTADAS" },
    { "RESET %s", "ZERAR %s" },
    { "RESET TAB TO ALL GAMES", "REDEFINIR ABA PARA TODOS OS JOGOS" },
    { "COPY OVERRIDES", "COPIAR OVERRIDES" },
    { "COPY OVERRIDES TO", "COPIAR OVERRIDES PARA" },
    { "EVERY GAME", "TODO JOGO" },
    { "EVERY GAME THAT HAS IT", "TODO JOGO QUE TENHA" },
    { "GAME DEFAULT", "PADRAO DO JOGO" },
    { "ALL: GAME DEFAULT", "TUDO: PADRAO DO JOGO" },
    { "ALL: PLAYERS CHOOSE", "TUDO: OS JOGADORES ESCOLEM" },
    { "PLAYERS CHOOSE", "JOGADORES ESCOLEM" },
    { "EVERYONE: GAME DEFAULT", "TODO MUNDO: PADRAO DO JOGO" },
    { "SET BY ROOM: %s", "DEFINIDO PELA SALA: %s" },
    { "SET BY ROOM: GAME DEFAULT", "DEFINIDO PELA SALA: PADRAO DO JOGO" },
    { "FORCED: %s", "FORCADO: %s" },
    { "LAYOUT", "LAYOUT" },
    { "TYPE", "TIPO" },
    { "STICK", "STICK" },
    { "C-STICK", "C-STICK" },
    { "BUTTONS  -  THIS COMPUTER", "BOTOES  -  ESTE COMPUTADOR" },
    { "GAMEPLAY", "JOGO" },
    { "SENT TO THE ROOM", "ENVIADO PARA A SALA" },
    { "RE-ORIGIN (HANDS OFF THE STICKS)", "RE-ORIGEM (MANOS FORA DOS STICKS)" },
    { "RE-ORIGINED: THE STICKS AND TRIGGERS AT REST ARE THE NEW CENTRE",
      "RE-ORIGEM: OS STICKS E TRIGGERS EM REPOSO SAO O NOVO CENTRO" },
    { "START: RELEASE CONTROLLER", "INICIO: SOLTE O CONTROLADOR" },
    { "X+Y+START HELD 3 S ON THE PAD DOES THE SAME", "X+Y+START SEGUROS 3 S NO PAD FAZ O MESMO" },
    { "PADROUTER: THE ROUTER TAKES THE ORIGIN (X+Y+START HELD 3 S ON THE PAD)",
      "PADROUTER: O ROUTER PEGA A ORIGEM (X+Y+START SEGUROS 3 S NO PAD)" },
    { "SDL GAMEPAD: CALIBRATED BY SDL (NO ORIGIN TO TAKE)", "PAD DO SDL: CALIBRADO PELO SDL (SEM ORIGEM PARA PEGAR)" },
    { "THAT NAME EXISTS: PICK IT FROM THE NAME LIST, OR TYPE ANOTHER",
      "ESSE NOME EXISTE: ESCOLHA NA LISTA DE NOMES, OU DIGITE OUTRO" },
    { "TOO MANY NAMED CONTROLLERS: UNSET ONE FIRST", "MUITOS CONTROLADORES COM NOME: TIRE O NOME DE UM PRIMEIRO" },
    { "UNNAMED: NAME IT TO KEEP CHANGES", "SEM NOME: DE UM NOME PARA GUARDAR MUDANCAS" },
    { "1 TO 4 LETTERS OR DIGITS, FOR %s LAYOUTS (%s)", "1 A 4 LETRAS OU DIGITOS, PARA LAYOUTS %s (%s)" },
    { "A NAME: 1 TO 4 LETTERS OR DIGITS", "UM NOME: 1 A 4 LETRAS OU DIGITOS" },
    { "A PAD: THE ON-SCREEN KEYBOARD.  ENTER OR OK: DONE", "UM PAD: TECLADO NA TELA.  ENTER OU OK: CONCLUIR" },
    { "NAME YOUR CHANGES", "NOMEIE AS MUDANCAS" },
    { "PRESS A KEY (ESC CANCELS)", "PRIMA UMA TECLA (ESC CANCELA)" },
    { "A: TEST BUTTONS", "A: TESTAR BOTAOES" },
    { "A: TYPE   B: DONE   (OR THE KEYBOARD)", "A: DIGITAR   B: CONCLUIR (OU O TECLADO)" },
    { "B: BACK", "B: VOLTAR" },
    { "Q / E OR THE SHOULDERS: TABS.  LEFT / RIGHT OR A: CHANGE.  B: BACK.  SAVED AS YOU GO",
      "Q / E OU OS SHOULDERS: ABAS.  ESQUERDA / DIREITA OU A: MUDAR.  B: VOLTAR.  SALVO CONFORME VOCE MUDAR" },
    { "LEFT / RIGHT OR A: CHANGE", "ESQUERDA / DIREITA OU A: MUDAR" },
    { "ENTER OR OK: DONE", "ENTER OU OK: CONCLUIR" },

    // storage / credits / day-night / import
    { "OPEN FOLDER", "ABRIR PASTA" },
    { "CACHE FOLDER", "PASTA DO CACHE" },
    { "ROMFS FOLDER", "PASTA ROMFS" },
    { "GAME DATA", "DADOS DO JOGO" },
    { "Import a game by clicking here.", "Importe um jogo clicando aqui." },
    { "%s IN USE: OPEN", "%s EM USO: ABRIR" },
    { "%s MADE", "%s CRIADO" },
    { "%s NOW HAS %s'S OVERRIDES", "%s AGORA TEM OS OVERRIDES DE %s" },
    { "COPIED %s", "COPIADO %s" },
    { "COULD NOT COPY (%s)", "NAO DEU PARA COPIAR (%s)" },
    { "COULDN'T START: %s", "NAO DEU PARA COMECAR: %s" },
    { "CLEAR %s", "LIMPAR %s" },
    { "CLEAR %s'S IMPORTED DATA?", "LIMPAR OS DADOS IMPORTADOS DE %s?" },
    { "CLEAR ALL", "LIMPAR TUDO" },
    { "CLEAR ALL GAME DATA", "LIMPAR TODOS OS DADOS DO JOGO" },
    { "CLEAR GAME DATA", "LIMPAR DADOS DO JOGO" },
    // the games page's actions
    { "RESET", "RESETAR" },
    { "REMOVE", "REMOVER" },
    { "DISABLE", "DESABILITAR" },
    { "ENABLE", "ATIVAR" },
    { "DISABLED", "DESABILITADO" },
    { "RESET %s?", "RESETAR %s?" },
    { "REMOVE %s?", "REMOVER %s?" },
    { "SELECT A GAME CARD TO RESET, REMOVE OR DISABLE IT", "ESCOLHA UM CARTAO DE JOGO PARA RESETAR, REMOVER OU DESABILITAR" },
    { "DELETES THE DATA AND PORTRAITS MADE FROM THIS GAME'S FILES. THEY ARE MADE AGAIN IN THE BACKGROUND WHEN NEXT NEEDED. YOUR GAME FILES ARE NOT TOUCHED.",
      "APAGA OS DADOS E RETRATOS FEITOS A PARTIR DOS ARQUIVOS DESTE JOGO. ELES SAO REFEITOS EM SEGUNDO PLANO QUANDO NECESSARIO. SEUS ARQUIVOS DE JOGO NAO SAO TOCADOS." },
    { "TAKES THIS GAME OUT OF THE LIBRARY. ITS FILES ON THIS COMPUTER ARE NOT DELETED. IF IT IS OPEN NOW, IT STAYS OPEN UNTIL THE PROGRAM RESTARTS.",
      "TIRA ESTE JOGO DA BIBLIOTECA. OS ARQUIVOS NO COMPUTADOR NAO SAO APAGADOS. SE ESTIVER ABERTO AGORA, CONTINUA ABERTO ATE O PROGRAMA REINICIAR." },
    { "%s DISABLED", "%s DESABILITADO" },
    { "%s ENABLED", "%s ATIVADO" },
    { "%s REMOVED FROM THE LIBRARY", "%s REMOVIDO DA BIBLIOTECA" },
    { "RESETTING %s: ITS DATA IS MADE AGAIN IN THE BACKGROUND", "RESETANDO %s: OS DADOS SAO REFEITOS EM SEGUNDO PLANO" },
    { "CAN'T DO THAT NOW: WAIT FOR THE IMPORT TO FINISH", "NAO DA PARA FAZER ISSO AGORA: ESPERE A IMPORTACAO ACABAR" },
    { "DROP A GAME'S FILE OR FOLDER ON THE WINDOW TO ADD IT", "ARRASTE O ARQUIVO OU A PASTA DE UM JOGO PARA A JANELA PARA ADICIONAR" },
    { "%d UNRECOGNISED FILE%s%s", "%d ARQUIVO%s NAO RECONHECIDO%s" },
    { " (IMPORT REPORT SAVED)", " (RELATORIO DE IMPORT SALVO)" },
    { "IMPORT REPORT SAVED", "RELATORIO DE IMPORT SALVO" },
    { "%s isn't there: connect its drive (it's found again by itself) or drop it here",
      "%s NAO ESTA AQUI: CONECTE O DRIVE (ELE E ENCONTRADO DE NOVO SOZINHO) OU ARRASTE-O PARA AQUI" },
    { "drop the %s copy here", "coloque a copia de %s aqui" },
    { "drop another copy here", "coloque outra copia aqui" },
    { "the file did not open: it is not the expected version", "o arquivo nao abriu: nao e a versao esperada" },
    { "standby: another copy is in use", "em espera: outra copia esta em uso" },
    { "standby: another source of this game is in use (remove it and restart to use this one)",
      "em espera: outra fonte deste jogo esta em uso (remova-a e reinicie para usar esta)" },
    { "not open in this run", "nao aberto nesta execucao" },
    { "this version has not been verified", "esta versao nao foi verificada" },
    { "an unverified version: it may play differently or fail to load", "uma versao nao verificada: pode funcionar diferente ou falhar ao carregar" },
    { "%d of %d fighters in this copy%s", "%d de %d lutadores nesta copia%s" },
    { " (an unverified version)", " (uma versao nao verificada)" },
    { "its files can't be read now", "nao e possivel ler os arquivos agora" },
    { "opened, but none of its fighters load", "abriu, mas nenhum lutador dele carrega" },
    { "checking", "verificando" },
    { "it stays open until the program restarts", "continua aberto ate o programa reiniciar" },
    { "enable it to use it again", "ative para usar de novo" },
    { "WAIT: THE LAST ONE IS STILL BEING DONE", "ESPERE: A ULTIMA ACAO AINDA ESTA ACONTECENDO" },
    { "COULDN'T START", "NAO DEU PARA COMECAR" },
    { "no such game", "jogo invalido" },
    { "%s: %s OF GAME DATA AND PORTRAITS DELETED (%llu FILES). THEY ARE MADE AGAIN IN THE BACKGROUND",
      "%s: %s DE DADOS DO JOGO E RETRATOS APAGADOS (%llu ARQUIVOS). ELES SAO REFEITOS EM SEGUNDO PLANO" },
    { "PRUNE", "LIMPAR" },
    { "PRUNE OLD COPIES", "LIMPAR COPIAS ANTIGAS" },
    { "PRUNE OLD COPIES?", "LIMPAR COPIAS ANTIGAS?" },
    { "PRUNE OLD COPIES: FREES %s", "LIMPAR COPIAS ANTIGAS: LIBERA %s" },
    { "PRUNED: %s FREED (%llu OLD COPIES)", "LIMPO: %s LIBERADO (%llu COPIAS ANTIGAS)" },
    { "NO OLD COPIES TO PRUNE", "NAO HA COPIAS ANTIGAS PARA LIMPAR" },
    { "DELETING...", "EXCLUINDO..." },
    { "SAVING...", "SALVANDO..." },
    { "IMPORTING", "IMPORTANDO" },
    { "IMPORTING %d%%", "IMPORTANDO %d%%" },
    { "Preparing a game", "PREPARANDO UM JOGO" },
    { "MEASURING...", "MEDINDO..." },
    { "PROBING", "TESTANDO..." },
    { "EXTRACTED", "EXTRAIDO" },
    { "EXTRACTED FOLDER", "PASTA EXTRAIDA" },
    { "FOUND", "ACHADO" },
    { "MISSING", "FALTANDO" },
    { "FAILED", "FALHOU" },
    { "NOT SAVED", "NAO SALVO" },
    { "READY", "PRONTO" },
    { "TRY AGAIN", "TENTAR DE NOVO" },
    { "SOON", "EM BREVE" },
    { "coming soon", "em breve" },
    { "RAW", "BRUTO" },
    { "A LINK OPENS IN YOUR BROWSER", "UM LINK ABRE NO SEU NAVEGADOR" },
    { "NO SOURCE LISTED YET", "AINDA NAO TEM FONTE LISTADA" },
    { "NO SOURCE LISTED", "SEM FONTE LISTADA" },
    { "CREDIT CLOSE", "FECHAR CREDITOS" },
    { "CREDIT LINK %d", "LINK DE CREDITO %d" },
    { "ON TV", "NA TV" },
    { "NOW PLAYING", "TOCANDO AGORA" },
    { "LIVE", "AO VIVO" },
    { "THEMES DOWN", "TEMAS DOWN" },
    { "THEMES UP", "TEMAS UP" },
    { "THEME", "TEMAS" },
    { "THEMES (THE HOST'S)", "TEMAS (DO HOST)" },
    { "PORTRAIT SIZE", "TAMANHO DO RETRATO" },
    { "PORTRAITS", "RETRATOS" },
    { "PORTRAITS DONE", "RETRATOS CONCLUIDOS" },
    { "RE-RENDER PORTRAITS", "RENDERIZAR RETRATOS NOVAMENTE" },
    { "RE-RENDER ALL", "RENDERIZAR TODOS NOVAMENTE" },
    { "RE-RENDER %s", "RENDERIZAR NOVAMENTE %s" },
    { "RE-RENDER %s'S PORTRAITS?", "RENDERIZAR NOVAMENTE OS RETRATOS DE %s?" },
    { "WHAT IS SAVED", "O QUE E SALVO" },
    { "SIZES AND SPACE USED: OPEN", "TAMANHOS E ESPACO USADO: ABRIR" },
    { "NIGHT MODE", "MODO NOITE" },
    { "DAY", "DIA" },
    { "NIGHT", "NOITE" },

    // the settings rows (the settings page translates its own; these cover any direct use)
    { "FULLSCREEN", "TELA CHEIA" },
    { "WINDOW MODE", "MODO DA JANELA" },
    { "WINDOWED", "JANELA" },
    { "BORDERLESS", "SEM BORDAS" },
    { "VSYNC", "SINCRONIZACAO VERTICAL" },
    { "FRAME PACING", "TEMPO DE FRAME" },
    { "GPU SYNC", "SINCRONIZACAO DE GPU" },
    { "INTERPOLATE", "INTERPOLACAO" },
    { "HUD", "PAINEL" },
    { "GRAPHICS", "GRAFICO" },
    { "QUALITY", "QUALIDADE" },
    { "3D RESOLUTION", "RESOLUCAO 3D" },
    { "SHADOWS", "SOMBRA" },
    { "BLOOM (ULTIMATE)", "BRILHO (ULTIMATE)" },
    { "FRAME RATE", "FPS" },
    { "SELECT SCREEN PREFETCH", "PRECARGA DA TELA DE SELECAO" },
    { "SOUND", "SOM" },
    { "MASTER VOLUME", "VOLUME MASTER" },
    { "MUSIC", "MUSICA" },
    { "EFFECTS", "EFEITOS" },
    { "VOICES", "VOZES" },
    { "CROSS-GAME HIT SOUNDS", "SONS DE GOLPE CRUZADOS" },
    { "MENU SOUNDS", "SONS DE MENU" },
    { "DROP AFTER", "DESCONECTA DEPOIS" },
    { "ROOM SIZE", "TAMANHO DA SALA" },
    { "SPECTATORS", "ESPECTADORES" },
    { "ROOM INPUT RULES", "REGRAS DE ENTRADA DA SALA" },
    { "UDP PORT", "PORTA UDP" },
    { "THEMES FOLDER", "PASTA DE TEMAS" },
    { "IMPORT CACHE", "CACHE DE IMPORT" },
    { "LANGUAGE", "IDIOMA" },
    { "DEBUG MODE", "MODO DEBUG" },
    { "ON", "LIGADO" },
    { "OFF", "DESLIGADO" },
    { "GAMECUBE ADAPTER", "ADAPTADOR GAMECUBE" },
    { "PADROUTER INPUT (PLAYTEST)", "ENTRADA DO PADROUTER (PLAYTEST)" },
    { "SHOW HITBOXES (F4)", "MOSTRA HITBOXES (F4)" },
    { "GAME CAMERA (F7)", "CAMERA DO JOGO (F7)" },
    { "PORTRAIT EFFECT", "EFEITO DE RETRATO" },
    { "SHOW STAGE LINES", "MOSTRA LINHAS DO ESTADO" },
    { "SHOW LEDGES", "MOSTRA BODEGAS" },
    { "SHOW SPAWN POINTS", "MOSTRA PONTOS DE SPAWN" },
    { "SHOW BLAST ZONE", "MOSTRA ZONA DE BLAST" },
    { "SHOW CAMERA RECT", "MOSTRA RECT DA CAMERA" },
    { "SHOW DIAMONDS", "MOSTRA DIAMANTES" },
    { "SHOW ROOT + FACING", "MOSTRA RAIZ + FACING" },
    { "SHOW LEDGE PROBE", "MOSTRA SONDADO DE BODEGA" },
    { "SHOW FLOOR LINE", "MOSTRA LINHA DO CHAO" },
    { "SHOW SKELETON", "MOSTRA ESQUELETO" },
    { "SHOW HURTBOXES + SHIELD", "MOSTRA HURTBOX + SHIELD" },
    { "SHOW HITBOXES", "MOSTRA HITBOXES" },

    // the controller page and the keyboard page (smashengine 0.5.0)
    { "GENERIC", "GENERICO" },
    { "KEYBOARD", "TECLADO" },
    { "THIS CONTROLLER", "ESTE CONTROLADOR" },
    { "  (DISCONNECTED)", "  (DESCONECTADO)" },
    { "NO CONTROLLER: THE NAME'S LAYOUTS", "SEM CONTROLADOR: OS LAYOUTS DO NOME" },
    { "PICK A CONTROLLER TYPE: ITS BUTTONS AND OPTIONS FOR THIS NAME, SAVED AS YOU GO",
      "ESCOLHA UM TIPO DE CONTROLADOR: SEUS BOTOES E OPCOES PARA ESTE NOME, SALVOS CONFORME VOCE MUDA" },
    { "NO NAME: THE DEFAULTS. CHANGE SOMETHING AND YOU NAME IT BEFORE LEAVING (OR LEAVE TWICE TO DISCARD)",
      "SEM NOME: OS PADROES. MUDE ALGO E DE UM NOME ANTES DE SAIR (OU SAIA DUAS VEZES PARA DESCARTAR)" },
    { "STICK LEFT", "STICK ESQUERDA" },
    { "STICK RIGHT", "STICK DIREITA" },
    { "STICK DOWN", "STICK BAIXO" },
    { "STICK UP", "STICK CIMA" },
    { "WALK", "ANDAR" },
    { "JUMP (X)", "PULO (X)" },
    { "SHIELD", "ESCUDO" },
    { "GRAB", "AGARRAR" },
    { "START", "INICIO" },
    { "C LEFT", "C ESQUERDA" },
    { "C RIGHT", "C DIREITA" },
    { "C DOWN", "C BAIXO" },
    { "C UP", "C CIMA" },
    { "RESTORE DEFAULT KEYS", "RESTAURAR TECLAS PADRAO" },
    { "WALK LEAN", "INCLINACAO DO ANDAR" },
    { "BUTTONS AND OPTIONS", "BOTOES E OPCOES" },
    { "STICK ANGLES", "ANGULOS DO STICK" },
    { "NO MODIFIER", "SEM MODIFICADOR" },
    { "HELD", "SEGURADO" },
    { "THIS ROW", "ESTA LINHA" },
    { "NOTHING: HOLD THE STICK KEYS", "NADA: SEGURE AS TECLAS DO STICK" },
    { "FULL TILT", "INCLINACAO TOTAL" },
    { "STRENGTH", "FORCA" },
    { "ANGLE %.2f DEG", "ANGULO %.2f GRAUS" },
    { "%d.%02d DEG", "%d.%02d GRAUS" },
    { "TILT %d%%", "INCLINACAO %d%%" },
    { "(N): MELEE'S BYTE. WHITE: NO MODIFIER, GREEN: MOD X, GOLD: MOD Y. WITH ONE MODIFIER HELD THE C KEYS PICK ITS C ANGLES AND THE C-STICK STAYS STILL; LEFT + RIGHT IS NEUTRAL",
      "(N): BYTE DO MELEE. BRANCO: SEM MODIFICADOR, VERDE: MOD X, DOURADO: MOD Y. COM UM MODIFICADOR SEGURADO AS TECLAS C PEGAM OS ANGULOS C DELE E O C-STICK FICA PARADO; ESQUERDA + DIREITA E NEUTRO" },
    // (the stick angles' own names: ctlprofile.c kAngles)
    { "SHIELD + DOWN DIAGONAL", "ESCUDO + BAIXO DIAGONAL" },
    { "SHIELD + UP DIAGONAL", "ESCUDO + CIMA DIAGONAL" },
    { "SHIELD DIAGONAL", "ESCUDO DIAGONAL" },

    // the controls page's new wording (smashengine 0.5.0) and its rows (ctltable.c)
    { "BUTTONS", "BOTOES" },
    { "EVERY LAYOUT OF IT GOES; CONTROLLERS WEARING IT SHOW + AGAIN",
      "TODO LAYOUT DELE SE VAI; CONTROLADORES COM ELE MOSTRAM + DE NOVO" },
    { "TO KEEP THEM, NAME THIS %s LAYOUT (%s). CLOSE AGAIN TO DISCARD THEM",
      "PARA GUARDA-LOS, DE UM NOME A ESTE LAYOUT %s (%s). FECHE DE NOVO PARA DESCARTAR" },
    { "%s  - ALL GAMES", "%s  - TODOS OS JOGOS" },
    { "STICK: MOVE (DEADZONE: BUTTONS)", "STICK: MOVER (ZONA MORTA: BOTOES)" },
    { "DIM: FROM ALL GAMES.  HIGHLIGHTED: SET HERE (ITS X, DELETE OR A PAD'S WEST BUTTON RESETS IT)",
      "ESCURO: DE TODOS OS JOGOS.  DESTACADO: DEFINIDO AQUI (SEU X, DELETE OU O BOTAO OESTE DO CONTROLE REDEFINE)" },
    { "ALL GAMES", "TODOS OS JOGOS" },
    { "STICK DEADZONE", "ZONA MORTA DO STICK" },
    { "RUMBLE", "VIBRACAO" },
    { "C-STICK SMASH HOLD", "SEGURAR C-STICK NO SMASH" },
    { "TAP JUMP", "PULO COM STICK" },
    { "BUFFER FRAMES", "FRAMES DE BUFFER" },
    { "BUFFER IN A PACK", "BUFFER EM UM PACOTE" },
    { "LIGHT SHIELD (ANALOG)", "ESCUDO LEVE (ANALOGICO)" },
    { "UCF 0.84", "UCF 0.84" },
    { "TRIGGER SHIELD", "ESCUDO NO GATILHO" },
    { "A+B SMASH", "SMASH COM A+B" },
    { "STICK SENSITIVITY", "SENSIBILIDADE DO STICK" },
    { "HOLD BUFFER", "SEGURAR BUFFER" },
    { "SHORT-HOP MACRO", "MACRO DE PULO CURTO" },
    { "GAMECUBE: Z GRABS, L / R SHIELD; CLASSIC N64: Z SHIELDS, R GRABS",
      "GAMECUBE: Z AGARRA, L / R ESCUDO; N64 CLASSICO: Z ESCUDO, R AGARRA" },
    { "CLASSIC N64", "N64 CLASSICO" },
    { "SMASH (CLASSIC N64: C-BUTTONS)", "SMASH (N64 CLASSICO: BOTOES C)" },
    { "DIRECTIONAL SMASH, OR THE N64 C-BUTTONS (JUMP)", "SMASH DIRECIONAL, OU OS BOTOES C DO N64 (PULO)" },
    { "NO HOLD", "SEM SEGURAR" },
    { "HOLD", "SEGURAR" },
    { "ON (AS SLIPPI)", "LIGADO (COMO NO SLIPPI)" },
    { "PARTIAL PRESS", "PRESSAO PARCIAL" },
    { "FULL CLICK (AS THE GAME)", "CLIQUE TOTAL (COMO NO JOGO)" },
    { "C-BUTTONS", "BOTOES C" },
    { "THE GAME'S", "DO JOGO" },
    { "THE GAME'S OWN", "DO PROPRIO JOGO" },
    { "EACH GAME'S", "DE CADA JOGO" },
    { "NONE", "NENHUM" },
    { "NOTHING", "NADA" },
    { "TAUNT", "PROVOCAR" },
    { "ATTACK", "ATACAR" },
    { "SPECIAL", "ESPECIAL" },
    { "JUMP", "PULO" },
    { "DEFAULT", "PADRAO" },
    { "ANGLE", "ANGULO" },
    { "SEE C-STICK", "VER C-STICK" },
    { "GRAB (N64 R)", "AGARRAR (R DO N64)" },
    { "SHIELD (N64 Z)", "ESCUDO (Z DO N64)" },
    { "1 FRAME", "1 FRAME" },
    { "3 FRAMES", "3 FRAMES" },
    { "5 FRAMES", "5 FRAMES" },
    { "10 FRAMES", "10 FRAMES" },
    { "1 FRAME (NO BUFFER)", "1 FRAME (SEM BUFFER)" },
    { "OFF (1 FRAME: NO BUFFER)", "DESLIGADO (1 FRAME: SEM BUFFER)" },
    { "GAME DEFAULT (HOLD)", "PADRAO DO JOGO (SEGURAR)" },
    { "GAME DEFAULT (NO HOLD)", "PADRAO DO JOGO (SEM SEGURAR)" },
    { "GAME DEFAULT (PARTIAL PRESS)", "PADRAO DO JOGO (PRESSAO PARCIAL)" },
    { "GAME DEFAULT (SMASH)", "PADRAO DO JOGO (SMASH)" },
    { "GAME DEFAULT (OFF)", "PADRAO DO JOGO (DESLIGADO)" },
    { "GAME DEFAULT (ON)", "PADRAO DO JOGO (LIGADO)" },
    { "GAME DEFAULT (10 FRAMES)", "PADRAO DO JOGO (10 FRAMES)" },
    { "THE GAME'S OWN (OFF)", "DO PROPRIO JOGO (DESLIGADO)" },
    { "THE GAME'S OWN (10 FRAMES)", "DO PROPRIO JOGO (10 FRAMES)" },
    { "NONE (THE GAME'S OWN)", "NENHUMA (A DO PROPRIO JOGO)" },
    { "GAMECUBE", "GAMECUBE" },

    // the keyboard page's held keys and the stick angle names (shell.c held_names, ctlprofile.c kAngles)
    { "LEFT", "ESQUERDA" },
    { "RIGHT", "DIREITA" },
    { "DOWN", "BAIXO" },
    { "UP", "CIMA" },
    { "MOD X", "MOD X" },
    { "MOD Y", "MOD Y" },
    { "DIAGONAL", "DIAGONAL" },
    { "HORIZONTAL", "HORIZONTAL" },
    { "VERTICAL", "VERTICAL" },

    // the device titles (ctlpos.c) and the controller type titles (ctld_type_title)
    { "GAMEPAD", "GENERICO" },
    { "KEYBOARD (LEFT)", "TECLADO (ESQUERDA)" },
    { "KEYBOARD (RIGHT)", "TECLADO (DIREITA)" },
    { "GAMECUBE: ADAPTER %d, PORT %d", "GAMECUBE: ADAPTADOR %d, PORTA %d" },
    { "GAMEPAD %d", "CONTROLE %d" },
    { "PAD ROUTER PORT %d", "PORTA DO PAD ROUTER %d" },

    // option values composed by ctltable.c (the captured value is translated too)
    { "%d FRAMES", "%d FRAMES" },
    { "GAME DEFAULT (%s)", "PADRAO DO JOGO (%s)" },
    { "THE GAME'S OWN (%s)", "DO PROPRIO JOGO (%s)" },

    // the option rows' help lines (ctltable.c)
    { "THIS COMPUTER: A SQUARE DEADZONE ON THE MAIN STICK, BEFORE THE GAME'S",
      "ESTE COMPUTADOR: UMA ZONA MORTA QUADRADA NO STICK PRINCIPAL, ANTES DA DO JOGO" },
    { "THIS COMPUTER (STORED; NOT SENT TO PADS YET)", "ESTE COMPUTADOR (GUARDADO; AINDA NAO ENVIADO AOS CONTROLES)" },
    { "WHAT THE C-STICK DOES; A GAME TAKES THE VALUES IT HAS", "O QUE O C-STICK FAZ; CADA JOGO USA OS VALORES QUE TEM" },
    { "HOLDING THE C-STICK CHARGES THE SMASH", "SEGURAR O C-STICK CARREGA O SMASH" },
    { "STICK UP JUMPS (EVERY GAME SHIPS IT ON)", "STICK PARA CIMA PULA (TODO JOGO VEM COM ISSO LIGADO)" },
    { "BRAWL, SMASH 4, ULTIMATE: 1 = NO BUFFER (SSB64 AND MELEE HAVE NONE)",
      "BRAWL, SMASH 4, ULTIMATE: 1 = SEM BUFFER (SSB64 E MELEE NAO TEM)" },
    { "THIS PLAYER ONLY: AN INPUT ACTS N FRAMES LATE, FOR PLAYERS USED TO A CONSOLE'S LAG",
      "SO ESTE JOGADOR: UMA ENTRADA AGE N FRAMES DEPOIS, PARA QUEM ESTA ACOSTUMADO COM O LAG DO CONSOLE" },
    { "THIS COMPUTER: OFF, ONLY A FULL PRESS SHIELDS", "ESTE COMPUTADOR: DESLIGADO, SO UM APERTO TOTAL ABRE O ESCUDO" },
    { "THE UNIVERSAL CONTROLLER FIX: DASHBACK, SHIELD DROP, ...", "A CORRECAO UNIVERSAL DE CONTROLE: DASHBACK, SHIELD DROP, ..." },
    { "THIS COMPUTER: A LIGHT TRIGGER PRESS SHIELDS, OR ONLY THE CLICK AS THE GAME DOES",
      "ESTE COMPUTADOR: UM TOQUE LEVE NO GATILHO ABRE O ESCUDO, OU SO O CLIQUE COMO NO JOGO" },
    { "A PRESS COUNTS WITHIN THE LAST N FRAMES; 1 = NO BUFFER", "UM APERTO CONTA DENTRO DOS ULTIMOS N FRAMES; 1 = SEM BUFFER" },
    { "REPLACES BUFFER FRAMES WHEN THE MATCH'S PACK TAKES THE BUFFER OVER (PM-LITE DOES)",
      "SUBSTITUI FRAMES DE BUFFER QUANDO O PACOTE DA PARTIDA ASSUME O BUFFER (O PM-LITE FAZ ISSO)" },
    { "THE GAME'S OWN (IT HAS NO OPTION TO TURN IT OFF)", "DO PROPRIO JOGO (ELE NAO TEM OPCAO DE DESLIGAR)" },
    { "THIS PLAYER ONLY: AN INPUT ACTS N FRAMES LATE (SMASH 4 AND ULTIMATE ON CONSOLE: ABOUT 6-7)",
      "SO ESTE JOGADOR: UMA ENTRADA AGE N FRAMES DEPOIS (SMASH 4 E ULTIMATE NO CONSOLE: CERCA DE 6-7)" },
    { "SPECIALS ONE FRAME LONGER; 1 = NO BUFFER", "ESPECIAIS UM FRAME MAIS LONGOS; 1 = SEM BUFFER" },
    { "OFF: A HELD BUTTON'S COMMAND EXPIRES AS IN SMASH 4", "DESLIGADO: O COMANDO DE UM BOTAO SEGURADO EXPIRA COMO NO SMASH 4" },
    { "OFF: JUMP + ATTACK KEEPS THE JUMP BUTTON'S HEIGHT", "DESLIGADO: PULO + ATAQUE MANTEM A ALTURA DO BOTAO DE PULO" },
};

static int g_lang;

void ui_lang_set(int lang) { g_lang = lang ? 1 : 0; }

static const char *tr_exact(const char *s)
{
    for (size_t i = 0; i < sizeof kUi / sizeof kUi[0]; i++)
        if (!strcmp(s, kUi[i].en)) return kUi[i].pt;
    return NULL;
}

// A printf conversion at p: its length in *step, and its kind: 's' text, 'n' number, '%' a literal percent. False when p does
// not start a conversion this table uses (the keys only hold %s and the plain numeric ones).
static bool fmt_spec(const char *p, int *step, char *kind)
{
    if (p[0] != '%') return false;
    if (p[1] == '%') { *step = 2; *kind = '%'; return true; }
    const char *q = p + 1;
    while (*q && strchr("-+ 0#", *q)) q++;
    while (*q >= '0' && *q <= '9') q++;
    if (*q == '.') { q++; while (*q >= '0' && *q <= '9') q++; }
    if (q[0] == 'l' && q[1] == 'l') q += 2;
    else if (*q == 'l' || *q == 'h') q++;
    const char c = *q;
    if (c == 's') *kind = 's';
    else if (c && strchr("diuoxXfFeEgG", c)) *kind = 'n';
    else return false;
    *step = (int)(q + 1 - p);
    return true;
}

// A number's run at s for the conversion spec[0..step): its digits (optional sign; decimal point for floats). True when at least
// one digit is there, its length in *n.
static bool fmt_take(const char *spec, int step, const char *s, size_t *n)
{
    const char c = spec[step - 1];
    size_t i = 0;
    if (s[i] == '-' || s[i] == '+') i++;
    const size_t d0 = i;
    if (c == 'f' || c == 'F' || c == 'e' || c == 'E' || c == 'g' || c == 'G') {
        while (s[i] >= '0' && s[i] <= '9') i++;
        if (s[i] == '.') { i++; while (s[i] >= '0' && s[i] <= '9') i++; }
    } else if (c == 'x' || c == 'X') {
        while ((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f') || (s[i] >= 'A' && s[i] <= 'F')) i++;
    } else if (c == 'o') {
        while (s[i] >= '0' && s[i] <= '7') i++;
    } else {
        while (s[i] >= '0' && s[i] <= '9') i++;
    }
    if (i == d0) return false;
    *n = i;
    return true;
}

#define UI_TR_CAPS 4
#define UI_TR_SLOTS 8
#define UI_TR_LEN 512
#define UI_TR_DEPTH 4

// Whether s matches the English pattern p (its conversions take what fmt_spec/fmt_take say); the captured runs are
// cap/caplen[0..*ncap), which grows in order as the conversions match and is put back when a branch fails.
static bool pat_match(const char *p, const char *s, const char **cap, size_t *caplen, int *ncap)
{
    if (!*p) return !*s;
    int step;
    char kind;
    if (fmt_spec(p, &step, &kind)) {
        if (kind == '%') return *s == '%' && pat_match(p + step, s + 1, cap, caplen, ncap);
        const int at = *ncap;
        if (at >= UI_TR_CAPS) return false;
        if (kind == 's') {
            const size_t max = strlen(s);
            for (size_t k = 1; k <= max; k++) {   // (the shortest run that lets the rest match)
                cap[at] = s, caplen[at] = k;
                *ncap = at + 1;
                if (pat_match(p + step, s + k, cap, caplen, ncap)) return true;
            }
            *ncap = at;
            return false;
        }
        size_t n = 0;
        if (!fmt_take(p, step, s, &n)) return false;
        cap[at] = s, caplen[at] = n;
        *ncap = at + 1;
        if (pat_match(p + step, s + n, cap, caplen, ncap)) return true;
        *ncap = at;
        return false;
    }
    return *p == *s && pat_match(p + 1, s + 1, cap, caplen, ncap);
}

// How many literal characters an English pattern has (the longer, the more specific: "ROOM %s  SPECTATING%s" beats
// "ROOM %s  %s" on a room's "ROOM ABCD  SPECTATING2").
static size_t pat_literals(const char *p)
{
    size_t n = 0;
    while (*p) {
        int step;
        char kind;
        if (fmt_spec(p, &step, &kind)) p += step, n += kind == '%';
        else p++, n++;
    }
    return n;
}

// One lookup: the exact English key, else the most specific English format key ("%s MADE", "DELETE %s?", ...) whose runs go
// into the Portuguese format (each captured run translated on its own too: "GAME DEFAULT (%s)" -> "PADRAO DO JOGO (SEGURAR)").
static const char *tr_apply(const char *s, int depth)
{
    const char *ex = tr_exact(s);
    if (ex || depth >= UI_TR_DEPTH) return ex ? ex : s;
    const char *best_pt = NULL;
    const char *best_cap[UI_TR_CAPS];
    size_t best_len[UI_TR_CAPS];
    int best_n = 0;
    size_t best_lit = 0;
    for (size_t i = 0; i < sizeof kUi / sizeof kUi[0]; i++) {
        const char *en = kUi[i].en, *pt = kUi[i].pt;
        if (!strchr(en, '%')) continue;
        const size_t lit = pat_literals(en);
        if (best_pt && lit <= best_lit) continue;
        const char *cap[UI_TR_CAPS];
        size_t caplen[UI_TR_CAPS];
        int ncap = 0;
        if (!pat_match(en, s, cap, caplen, &ncap)) continue;
        best_pt = pt, best_n = ncap, best_lit = lit;
        memcpy(best_cap, cap, sizeof cap);
        memcpy(best_len, caplen, sizeof caplen);
    }
    if (!best_pt) return s;
    static char buf[UI_TR_SLOTS][UI_TR_LEN];
    static int at;
    char *out = buf[at];
    at = (at + 1) % UI_TR_SLOTS;
    size_t o = 0;
    int ci = 0;
    for (const char *q = best_pt; *q && o + 1 < UI_TR_LEN;) {
        int step;
        char kind;
        if (fmt_spec(q, &step, &kind)) {
            if (kind == '%') { out[o++] = '%', q += step; continue; }
            if (ci < best_n) {
                char sub[UI_TR_LEN];
                size_t sl = best_len[ci] < sizeof sub - 1 ? best_len[ci] : sizeof sub - 1;
                memcpy(sub, best_cap[ci], sl), sub[sl] = 0;
                const char *tr = tr_apply(sub, depth + 1);
                size_t tl = strlen(tr);
                if (o + tl >= UI_TR_LEN) tl = UI_TR_LEN - 1 - o;
                memcpy(out + o, tr, tl), o += tl;
                ci++, q += step;
                continue;
            }
        }
        out[o++] = *q++;
    }
    out[o] = 0;
    return out;
}

const char *ui_tr(const char *s)
{
    if (!s || !g_lang) return s;
    return tr_apply(s, 0);
}
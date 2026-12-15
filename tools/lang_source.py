#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""The menu's translations, kept in one table and written out as the
wii/lang/<lang>.po files the build embeds (wii/core/i18n.cpp).

    python tools/lang_source.py

English is the msgid: the text exactly as the code has it. {1}, {2}...
are filled in by the menu and may move within a translation. A missing
entry shows in English. Players can override any of them with
sd:/riftwii/lang/<lang>.po (same format).
"""

import os
import re

LANGS = ["es", "ja", "pt", "it"]
NAMES = {"es": "Spanish", "ja": "Japanese", "pt": "Portuguese", "it": "Italian"}

# msgid: (es, ja, pt, it)
T = {

    # HOME Menu player assignment
    "Player numbers": (
        "Números de jugador",
        "プレイヤー番号",
        "Números dos jogadores",
        "Numeri giocatore"),
    "Player {1}": (
        "Jugador {1}",
        "プレイヤー{1}",
        "Jogador {1}",
        "Giocatore {1}"),
    "Assign": (
        "Asignar",
        "割り当て",
        "Atribuir",
        "Assegna"),
    "Wii Remote + Classic Controller": (
        "Mando de Wii + mando clásico",
        "Wiiリモコン + クラシックコントローラー",
        "Wii Remote + Controle Clássico",
        "Telecomando Wii + controller classico"),
    "Player numbers need registered controllers. Pair them with SYNC first.": (
        "Los números de jugador necesitan mandos registrados. Sincronízalos primero con SYNC.",
        "プレイヤー番号には登録済みのコントローラーが必要です。先にSYNCで登録してください。",
        "Os números dos jogadores precisam de controles registrados. Sincronize-os com SYNC primeiro.",
        "I numeri giocatore richiedono controller registrati. Sincronizzali prima con SYNC."),
    "Choose Assign, then press a controller button.": (
        "Elige Asignar y pulsa un botón del mando.",
        "割り当てを選んで、コントローラーのボタンを押してください。",
        "Escolha Atribuir e aperte um botão do controle.",
        "Scegli Assegna, poi premi un pulsante del controller."),
    "Wii games use these numbers. The menu keeps its current numbers.": (
        "Los juegos de Wii usarán estos números. El menú mantiene los actuales.",
        "Wiiのゲームではこの番号を使います。メニューの番号は変わりません。",
        "Os jogos de Wii usam estes números. O menu mantém os números atuais.",
        "I giochi Wii usano questi numeri. Il menu mantiene quelli attuali."),
    "Pair this controller with SYNC first.": (
        "Sincroniza este mando con SYNC primero.",
        "先にこのコントローラーをSYNCで登録してください。",
        "Sincronize este controle com SYNC primeiro.",
        "Sincronizza prima questo controller con SYNC."),
    "Press any button on the controller for Player {1}.": (
        "Pulsa un botón del mando para el jugador {1}.",
        "プレイヤー{1}にするコントローラーのボタンを押してください。",
        "Aperte um botão do controle para o jogador {1}.",
        "Premi un pulsante del controller per il giocatore {1}."),
    "Y: view  Z: settings  L/R: pages": (
        "Y: vista  Z: ajustes  L/R: páginas",
        "Y: 表示  Z: 設定  L/R: ページ",
        "Y: visão  Z: opções  L/R: páginas",
        "Y: vista  Z: opzioni  L/R: pagine"),
    # Home
    "This GameCube file changed or cannot be read. Use Settings > Drives > Look for games again.": (
        "El archivo de GameCube cambió o no se puede leer. Usa Ajustes > Unidades > Buscar juegos de nuevo.",
        "ゲームキューブのファイルが変わったか、読めません。設定 > ドライブ > ゲームをもう一度探す を使ってください。",
        "O arquivo de GameCube mudou ou não pode ser lido. Use Configurações > Unidades > Procurar jogos de novo.",
        "Il file GameCube è cambiato o non è leggibile. Usa Impostazioni > Unità > Cerca di nuovo i giochi."),
    "Layout": ("Diseño", "レイアウト", "Layout", "Disposizione"),
    "Choose": ("Elegir", "選ぶ", "Escolher", "Scegli"),
    "All games": ("Todos los juegos", "すべてのゲーム", "Todos os jogos", "Tutti i giochi"),
    "Recently played": ("Jugados hace poco", "最近遊んだゲーム", "Jogados recentemente", "Giocati di recente"),
    "No game on these drives was played from RiftWii yet. Press 1 for all games.": (
        "Aún no se ha jugado desde RiftWii a ningún juego de estas unidades. Pulsa 1 para ver todos.",
        "これらのドライブのゲームはまだRiftWiiで遊んでいません。1ですべてのゲームを表示します。",
        "Nenhum jogo destas unidades foi jogado pelo RiftWii ainda. Aperte 1 para ver todos.",
        "Nessun gioco di queste unità è stato ancora giocato da RiftWii. Premi 1 per vederli tutti."),
    # {1} month, {2} day.
    "{1}/{2}": ("{2}/{1}", "{1}/{2}", "{2}/{1}", "{2}/{1}"),
    "Played once, on {1}": ("Jugado una vez, el {1}", "{1}に1回遊びました", "Jogado uma vez, em {1}", "Giocato una volta, il {1}"),
    "Played {1} times, last on {2}": ("Jugado {1} veces, la última el {2}", "{1}回遊びました (最後は{2})",
                                      "Jogado {1} vezes, a última em {2}", "Giocato {1} volte, l'ultima il {2}"),
    "1: view   2: settings   -/+: pages   B: A to Z": (
        "1: vista   2: ajustes   -/+: páginas   B: A a Z",
        "1: 表示   2: 設定   -/+: ページ   B: A〜Z",
        "1: visão   2: configurações   -/+: páginas   B: A a Z",
        "1: vista   2: impostazioni   -/+: pagine   B: dalla A alla Z"),
    "Page {1} of {2}": ("Página {1} de {2}", "{1} / {2} ページ", "Página {1} de {2}", "Pagina {1} di {2}"),
    "{1}: no games in /wbfs or /games": ("{1}: no hay juegos en /wbfs ni en /games", "{1}: /wbfs と /games にゲームがありません",
                                         "{1}: nenhum jogo em /wbfs ou /games", "{1}: nessun gioco in /wbfs o /games"),
    "SD: no card": ("SD: sin tarjeta", "SD: カードがありません", "SD: sem cartão", "SD: nessuna scheda"),
    "No d2x cIOS in 249-251: games cannot boot yet": (
        "No hay cIOS d2x en 249-251: los juegos aún no pueden arrancar",
        "249〜251にd2x cIOSがありません: まだゲームを起動できません",
        "Nenhum cIOS d2x em 249-251: os jogos ainda não podem iniciar",
        "Nessun cIOS d2x in 249-251: i giochi non possono ancora partire"),
    "No games found (usb:/wbfs, usb:/games, sd:/wbfs, sd:/games)": (
        "No se encontraron juegos (usb:/wbfs, usb:/games, sd:/wbfs, sd:/games)",
        "ゲームが見つかりません (usb:/wbfs, usb:/games, sd:/wbfs, sd:/games)",
        "Nenhum jogo encontrado (usb:/wbfs, usb:/games, sd:/wbfs, sd:/games)",
        "Nessun gioco trovato (usb:/wbfs, usb:/games, sd:/wbfs, sd:/games)"),
    "No games found (usb:/wbfs, usb:/games)": (
        "No se encontraron juegos (usb:/wbfs, usb:/games)",
        "ゲームが見つかりません (usb:/wbfs, usb:/games)",
        "Nenhum jogo encontrado (usb:/wbfs, usb:/games)",
        "Nessun gioco trovato (usb:/wbfs, usb:/games)"),
    "No games found (sd:/wbfs, sd:/games)": (
        "No se encontraron juegos (sd:/wbfs, sd:/games)",
        "ゲームが見つかりません (sd:/wbfs, sd:/games)",
        "Nenhum jogo encontrado (sd:/wbfs, sd:/games)",
        "Nessun gioco trovato (sd:/wbfs, sd:/games)"),
    "No games found": (
        "No se encontraron juegos",
        "ゲームが見つかりません",
        "Nenhum jogo encontrado",
        "Nessun gioco trovato"),
    "Reading the SD card...": ("Leyendo la tarjeta SD...", "SDカードを読み込んでいます...", "Lendo o cartão SD...",
                               "Lettura della scheda SD..."),
    "Reading the USB drive... (a big drive takes a moment)": (
        "Leyendo la unidad USB... (una unidad grande tarda un poco)",
        "USBドライブを読み込んでいます...(大きなドライブは少し時間がかかります)",
        "Lendo a unidade USB... (uma unidade grande demora um pouco)",
        "Lettura dell'unità USB... (un'unità grande richiede un momento)"),
    # {1} a game's name: picked on Home while the drives were still being read.
    "{1} opens once RiftWii has finished reading the drives.": (
        "{1} se abrirá cuando RiftWii termine de leer las unidades.",
        "{1}は、RiftWiiがドライブを読み終わると開きます。",
        "{1} abre quando o RiftWii terminar de ler as unidades.",
        "{1} si aprirà quando RiftWii avrà finito di leggere le unità."),
    "{1} opens once RiftWii has finished reading the SD card.": (
        "{1} se abrirá cuando RiftWii termine de leer la tarjeta SD.",
        "{1}は、RiftWiiがSDカードを読み終わると開きます。",
        "{1} abre quando o RiftWii terminar de ler o cartão SD.",
        "{1} si aprirà quando RiftWii avrà finito di leggere la scheda SD."),
    "Mod settings open after the scan. Play checks for mods and skips the rest of the game list.": (
        "Los ajustes de mods se abren al terminar la lectura. Jugar busca mods y omite el resto de la lista de juegos.",
        "MOD設定は読み込み後に開けます。プレイを選ぶとMODを確認し、残りのゲーム一覧の読み込みを省きます。",
        "As opções de mods abrem após a leitura. Jogar procura mods e pula o resto da lista de jogos.",
        "Le impostazioni delle mod si aprono a lettura conclusa. Gioca cerca le mod e salta il resto dell'elenco dei giochi."),
    "Checking for mods before play...": (
        "Buscando mods antes de jugar...",
        "プレイ前にMODを確認しています...",
        "Procurando mods antes de jogar...",
        "Ricerca delle mod prima di giocare..."),
    "RiftWii is still reading the drives.": (
        "RiftWii todavía está leyendo las unidades.",
        "RiftWiiはまだドライブを読み込んでいます。",
        "O RiftWii ainda está lendo as unidades.",
        "RiftWii sta ancora leggendo le unità."),
    "Go back to Home and open this again once your games are shown.": (
        "Vuelve a Inicio y abre esto de nuevo cuando se muestren tus juegos.",
        "ホームに戻り、ゲームが表示されてからもう一度開いてください。",
        "Volte ao Início e abra isto de novo quando seus jogos aparecerem.",
        "Torna alla Home e riapri questa pagina quando vengono mostrati i tuoi giochi."),
    "Waiting for RiftWii to finish reading the drives...": (
        "Esperando a que RiftWii termine de leer las unidades...",
        "RiftWiiがドライブを読み終わるのを待っています...",
        "Esperando o RiftWii terminar de ler as unidades...",
        "In attesa che RiftWii finisca di leggere le unità..."),
    "Reading the disc...": ("Leyendo el disco...", "ディスクを読み込んでいます...", "Lendo o disco...", "Lettura del disco..."),
    "scan failed": ("error al buscar", "検索に失敗しました", "falha na busca", "ricerca non riuscita"),
    "(the menu runs under IOS {1}; USB drives need a base-58 cIOS for that, or set the menu IOS back to 58)": (
        "(el menú usa el IOS {1}; para eso las unidades USB necesitan un cIOS con base 58, o vuelve a poner el IOS del menú en 58)",
        "(メニューはIOS {1}で動作中です。USBドライブにはベース58のcIOSが必要です。またはメニューIOSを58に戻してください)",
        "(o menu usa o IOS {1}; para isso as unidades USB precisam de um cIOS com base 58, ou volte o IOS do menu para 58)",
        "(il menu usa l'IOS {1}; per questo le unità USB richiedono un cIOS con base 58, oppure riporta l'IOS del menu a 58)"),
    "(after the failed launch RiftWii came back under IOS {1}, which cannot read the drive here; start RiftWii again from the Homebrew Channel)": (
        "(tras el inicio fallido RiftWii volvió con el IOS {1}, que aquí no puede leer la unidad; vuelve a iniciar RiftWii desde el Homebrew Channel)",
        "(起動に失敗した後、RiftWiiはIOS {1}で戻りました。このIOSではドライブを読めません。Homebrew ChannelからRiftWiiを起動し直してください)",
        "(depois da falha ao iniciar, o RiftWii voltou com o IOS {1}, que aqui não lê a unidade; inicie o RiftWii de novo pelo Homebrew Channel)",
        "(dopo l'avvio non riuscito RiftWii è tornato con l'IOS {1}, che qui non legge l'unità; riavvia RiftWii dall'Homebrew Channel)"),
    "No disc in the drive": ("No hay disco en la unidad", "ディスクが入っていません", "Nenhum disco na unidade",
                             "Nessun disco nell'unità"),
    "Disc drive": ("Lector de discos", "ディスクドライブ", "Leitor de discos", "Lettore di dischi"),
    "USB drive": ("Unidad USB", "USBドライブ", "Unidade USB", "Unità USB"),
    "SD card": ("Tarjeta SD", "SDカード", "Cartão SD", "Scheda SD"),
    "Sun": ("Dom", "日", "Dom", "Dom"),
    "Mon": ("Lun", "月", "Seg", "Lun"),
    "Tue": ("Mar", "火", "Ter", "Mar"),
    "Wed": ("Mié", "水", "Qua", "Mer"),
    "Thu": ("Jue", "木", "Qui", "Gio"),
    "Fri": ("Vie", "金", "Sex", "Ven"),
    "Sat": ("Sáb", "土", "Sáb", "Sab"),
    # {1} 12-hour hour, {2} minutes, {3} 24-hour hour.
    "{1}:{2} AM": ("{1}:{2} a. m.", "午前 {1}:{2}", "{3}:{2}", "{3}:{2}"),
    "{1}:{2} PM": ("{1}:{2} p. m.", "午後 {1}:{2}", "{3}:{2}", "{3}:{2}"),
    "{1} {2}/{3}": ("{1} {3}/{2}", "{2}/{3} ({1})", "{1} {3}/{2}", "{1} {3}/{2}"),
    "MODS": ("MODS", "MOD", "MODS", "MOD"),

    # Game page
    "Back": ("Atrás", "もどる", "Voltar", "Indietro"),
    "Start": ("Jugar", "はじめる", "Jogar", "Gioca"),
    "Saves": ("Partidas", "セーブ", "Saves", "Salvataggi"),
    "On the Wii": ("En la Wii", "Wii本体", "No Wii", "Sulla Wii"),
    "SD, from Wii save": ("SD, desde la de la Wii", "SD (Wiiのセーブから)", "SD, a partir do save do Wii", "SD, dal salvataggio Wii"),
    "SD, fresh start": ("SD, empezar de cero", "SD (最初から)", "SD, do zero", "SD, da zero"),
    "SD, emulated NAND": ("SD, NAND emulada", "SD (エミュNAND)", "SD, NAND emulada", "SD, NAND emulata"),
    "Kept by the pack": ("Las gestiona el pack", "パックが管理", "Controlados pelo pack", "Gestiti dal pacchetto"),
    "This pack keeps its own saves. Turn it off to choose here.": (
        "Este pack guarda sus propias partidas. Desactívalo para elegir aquí.",
        "このパックは独自のセーブを使います。ここで選ぶにはパックをオフにしてください。",
        "Este pack guarda seus próprios saves. Desative-o para escolher aqui.",
        "Questo pacchetto ha i propri salvataggi. Disattivalo per scegliere qui."),
    "Saves go to the SD card, starting from the Wii's save.": (
        "Las partidas se guardan en la SD, empezando por la de la Wii.",
        "セーブはSDカードに保存されます(Wiiのセーブから始めます)。",
        "Os saves vão para o cartão SD, começando pelo save do Wii.",
        "I salvataggi vanno sulla scheda SD, partendo da quello della Wii."),
    "Saves go to the SD card, starting fresh.": (
        "Las partidas se guardan en la SD, empezando de cero.",
        "セーブはSDカードに保存されます(最初から始めます)。",
        "Os saves vão para o cartão SD, começando do zero.",
        "I salvataggi vanno sulla scheda SD, partendo da zero."),
    "Saves go to {1}, shared with other loaders.": (
        "Las partidas se guardan en {1}, compartidas con otros cargadores.",
        "セーブは{1}に保存され、他のローダーと共有されます。",
        "Os saves vão para {1}, compartilhados com outros loaders.",
        "I salvataggi vanno in {1}, condivisi con altri loader."),
    "{1} can't hold saves: use a short folder on the SD card or the USB drive.": (
        "{1} no puede guardar partidas: usa una carpeta corta de la SD o de la unidad USB.",
        "{1}にはセーブできません。SDカードかUSBドライブの短いフォルダを使ってください。",
        "{1} não pode guardar saves: use uma pasta curta do cartão SD ou da unidade USB.",
        "{1} non può contenere salvataggi: usa una cartella breve della scheda SD o dell'unità USB."),
    "Saves stay on the Wii, as usual.": ("Las partidas se quedan en la Wii, como siempre.",
                                         "セーブはいつも通りWii本体に保存されます。",
                                         "Os saves ficam no Wii, como sempre.",
                                         "I salvataggi restano sulla Wii, come sempre."),
    "Broken": ("Dañado", "エラー", "Com erro", "Danneggiato"),
    "On": ("Sí", "オン", "Sim", "Sì"),
    "Off": ("No", "オフ", "Não", "No"),
    "Mods": ("Mods", "MOD", "Mods", "Mod"),
    "None": ("Ninguno", "なし", "Nenhum", "Nessuno"),
    "{1} switched on": ("{1} activados", "{1}個オン", "{1} ativados", "{1} attivi"),
    "On: {1}": ("Activados: {1}", "オン: {1}", "Ativados: {1}", "Attivi: {1}"),
    "No mods for this game.": ("No hay mods para este juego.", "このゲームのMODはありません。", "Nenhum mod para este jogo.",
                               "Nessuna mod per questo gioco."),
    "1 mod pack for this game. Press A to turn it on.": (
        "1 paquete de mods para este juego. Pulsa A para activarlo.",
        "このゲームのMODパックが1個あります。Aでオンにできます。",
        "1 pacote de mods para este jogo. Aperte A para ativá-lo.",
        "1 pacchetto di mod per questo gioco. Premi A per attivarlo."),
    "{1} mod packs for this game. Press A to turn them on.": (
        "{1} paquetes de mods para este juego. Pulsa A para activarlos.",
        "このゲームのMODパックが{1}個あります。Aでオンにできます。",
        "{1} pacotes de mods para este jogo. Aperte A para ativá-los.",
        "{1} pacchetti di mod per questo gioco. Premi A per attivarli."),
    "No mods on the SD card": ("No hay mods en la tarjeta SD", "SDカードにMODがありません", "Nenhum mod no cartão SD",
                               "Nessuna mod sulla scheda SD"),
    "No mods for this game": ("No hay mods para este juego", "このゲームのMODはありません", "Nenhum mod para este jogo",
                              "Nessuna mod per questo gioco"),
    "1 XML file is for another game": (
        "1 archivo XML es de otro juego",
        "1個のXMLは他のゲーム用です",
        "1 arquivo XML é de outro jogo",
        "1 file XML è per un altro gioco"),
    "{1} XML files are for other games": (
        "{1} archivos XML son de otros juegos",
        "{1}個のXMLは他のゲーム用です",
        "{1} arquivos XML são de outros jogos",
        "{1} file XML sono per altri giochi"),
    "Package scan failed; go back and try again": ("Error al leer los packs; vuelve atrás e inténtalo de nuevo",
                                                   "パックの読み込みに失敗しました。もどってやり直してください",
                                                   "Falha ao ler os packs; volte e tente de novo",
                                                   "Lettura dei pacchetti non riuscita; torna indietro e riprova"),
    "This XML cannot be read; the error is listed under it.": (
        "Este XML no se puede leer; el error aparece debajo.",
        "このXMLは読み込めません。エラーは下に表示されています。",
        "Este XML não pode ser lido; o erro aparece abaixo.",
        "Questo XML non può essere letto; l'errore è indicato sotto."),
    "This XML cannot be read; fix it on the card and come back.": (
        "Este XML no se puede leer; corrígelo en la tarjeta y vuelve.",
        "このXMLは読み込めません。カード上で直してからもどってください。",
        "Este XML não pode ser lido; corrija-o no cartão e volte.",
        "Questo XML non può essere letto; correggilo sulla scheda e torna."),
    "This pack cannot be turned on.": ("Este pack no se puede activar.", "このパックはオンにできません。",
                                       "Este pack não pode ser ativado.", "Questo pacchetto non può essere attivato."),
    "Off. A turns it on.": ("Desactivado. A lo activa.", "オフ。Aでオンになります。", "Desativado. A ativa.",
                            "Disattivato. A lo attiva."),
    "Off. A turns it on and shows its setting.": ("Desactivado. A lo activa y muestra su opción.",
                                                  "オフ。Aでオンになり、設定が表示されます。",
                                                  "Desativado. A ativa e mostra sua opção.",
                                                  "Disattivato. A lo attiva e ne mostra l'opzione."),
    "Off. A turns it on and shows its {1} settings.": ("Desactivado. A lo activa y muestra sus {1} opciones.",
                                                       "オフ。Aでオンになり、{1}個の設定が表示されます。",
                                                       "Desativado. A ativa e mostra suas {1} opções.",
                                                       "Disattivato. A lo attiva e ne mostra le {1} opzioni."),
    "On. It applies as a whole.": ("Activado. Se aplica completo.", "オン。まとめて適用されます。",
                                   "Ativado. É aplicado por inteiro.", "Attivato. Si applica per intero."),
    "On, but nothing chosen yet: pick its settings below.": (
        "Activado, pero sin nada elegido: elige sus opciones abajo.",
        "オンですが、まだ何も選ばれていません。下で設定を選んでください。",
        "Ativado, mas nada escolhido ainda: escolha as opções abaixo.",
        "Attivato, ma non hai ancora scelto nulla: scegli le opzioni qui sotto."),
    "On, {1} of {2} settings chosen.": ("Activado, {1} de {2} opciones elegidas.", "オン。{2}個中{1}個の設定を選択中。",
                                        "Ativado, {1} de {2} opções escolhidas.", "Attivato, {1} di {2} opzioni scelte."),
    "No game is selected; go back and pick one.": ("No hay ningún juego elegido; vuelve y elige uno.",
                                                   "ゲームが選ばれていません。もどって選んでください。",
                                                   "Nenhum jogo escolhido; volte e escolha um.",
                                                   "Nessun gioco scelto; torna indietro e scegline uno."),
    "Preparing the mods...": ("Preparando los mods...", "MODを準備しています...", "Preparando os mods...",
                              "Preparazione delle mod..."),

    # Cheats and picture
    "Cheats": ("Trucos", "チート", "Trapaças", "Trucchi"),
    "Picture width": ("Ancho de imagen", "画面の幅", "Largura da imagem", "Larghezza immagine"),
    "Deflicker": ("Antiparpadeo", "ちらつき防止", "Antitremulação", "Antisfarfallio"),
    "Black borders": ("Bordes negros", "黒い枠", "Bordas pretas", "Bordi neri"),
    "Region video fix": ("Corrección de vídeo por región", "地域ビデオ修正", "Correção de vídeo por região", "Correzione video per regione"),
    "Framebuffer": ("Framebuffer", "フレームバッファ", "Framebuffer", "Framebuffer"),
    "704 pixels": ("704 píxeles", "704ピクセル", "704 pixels", "704 pixel"),
    "720 pixels (full)": ("720 píxeles (completo)", "720ピクセル (全体)", "720 pixels (total)", "720 pixel (pieno)"),
    "Game's own": ("El del juego", "ゲームのまま", "O do jogo", "Del gioco"),
    "Off (sharp)": ("No (nítido)", "オフ (くっきり)", "Não (nítido)", "No (nitido)"),
    "Low": ("Bajo", "弱", "Baixo", "Basso"),
    "Medium": ("Medio", "中", "Médio", "Medio"),
    "High": ("Alto", "強", "Alto", "Alto"),
    "Remove": ("Quitar", "なくす", "Remover", "Rimuovi"),
    "Keep": ("Dejar", "そのまま", "Manter", "Mantieni"),
    "Remove all (experimental)": ("Quitar todo (experimental)", "すべてなくす（実験的）", "Remover tudo (experimental)",
                                  "Rimuovi tutto (sperimentale)"),
    "Remove all": ("Quitar todo", "すべてなくす", "Remover tudo", "Rimuovi tutto"),
    "Default ({1})": ("Predeterminado ({1})", "標準 ({1})", "Padrão ({1})", "Predefinito ({1})"),
    "On, none picked": ("Sí, ninguno elegido", "オン (未選択)", "Sim, nenhuma escolhida", "Sì, nessuno scelto"),
    "On, {1} picked": ("Sí, {1} elegidos", "オン ({1}個)", "Sim, {1} escolhidas", "Sì, {1} scelti"),
    "Remove stretches the picture over the bars at the sides. Remove all also stretches it over the bars at the top and bottom: experimental, some games show a broken picture or crash with it.": (
        "Quitar estira la imagen sobre las barras de los lados. Quitar todo también la estira sobre las barras de arriba y abajo: es experimental, con ello algunos juegos muestran una imagen rota o se cuelgan.",
        "「なくす」にすると左右の黒い帯の上まで画面を引き伸ばします。「すべてなくす」は上下の帯の上まで引き伸ばします。実験的な機能で、画面が崩れたり止まったりするゲームがあります。",
        "Remover estica a imagem sobre as barras dos lados. Remover tudo também a estica sobre as barras de cima e de baixo: é experimental, com isso alguns jogos mostram a imagem quebrada ou travam.",
        "Rimuovi allarga l'immagine sopra le bande ai lati. Rimuovi tutto la allarga anche sopra le bande in alto e in basso: è sperimentale, con questa opzione alcuni giochi mostrano un'immagine rovinata o si bloccano."),
    "Last time, this game left black borders on all sides.": ("La última vez, este juego dejó bordes negros por todos lados.",
                                                              "前回、このゲームは上下左右に黒い枠がありました。",
                                                              "Da última vez, este jogo deixou bordas pretas em todos os lados.",
                                                              "L'ultima volta questo gioco ha lasciato bordi neri su tutti i lati."),
    "Last time, this game left black borders at the sides.": ("La última vez, este juego dejó bordes negros a los lados.",
                                                              "前回、このゲームは左右に黒い枠がありました。",
                                                              "Da última vez, este jogo deixou bordas pretas nas laterais.",
                                                              "L'ultima volta questo gioco ha lasciato bordi neri ai lati."),
    "Last time, this game left black borders at the top and bottom.": (
        "La última vez, este juego dejó bordes negros arriba y abajo.",
        "前回、このゲームは上下に黒い枠がありました。",
        "Da última vez, este jogo deixou bordas pretas em cima e embaixo.",
        "L'ultima volta questo gioco ha lasciato bordi neri sopra e sotto."),
    "Last time, this game filled the whole screen.": ("La última vez, este juego llenó toda la pantalla.",
                                                      "前回、このゲームは画面全体に表示されました。",
                                                      "Da última vez, este jogo preencheu a tela inteira.",
                                                      "L'ultima volta questo gioco ha riempito tutto lo schermo."),
    "Use cheats": ("Usar trucos", "チートを使う", "Usar trapaças", "Usa trucchi"),
    "Get the latest cheats": ("Descargar los últimos trucos", "最新のチートを取得", "Baixar as trapaças mais recentes",
                              "Scarica i trucchi più recenti"),
    "Download cheats": ("Descargar trucos", "チートをダウンロード", "Baixar trapaças", "Scarica trucchi"),
    "Download": ("Descargar", "ダウンロード", "Baixar", "Scarica"),
    "Edit first": ("Edítalo antes", "先に編集", "Edite antes", "Da modificare"),
    "The cheats are in {1}. Edit it on a computer to add your own.": (
        "Los trucos están en {1}. Edítalo en un ordenador para añadir los tuyos.",
        "チートは {1} にあります。パソコンで編集すると自分のコードを追加できます。",
        "As trapaças estão em {1}. Edite-o num computador para adicionar as suas.",
        "I trucchi sono in {1}. Modificalo su un computer per aggiungerne di tuoi."),
    "Downloading cheats...": ("Descargando trucos...", "チートをダウンロードしています...", "Baixando trapaças...",
                              "Download dei trucchi..."),
    "{1} cheats. Turn on the ones you want.": ("{1} trucos. Activa los que quieras.", "チートは{1}個です。使うものをオンにしてください。",
                                               "{1} trapaças. Ative as que quiser.", "{1} trucchi. Attiva quelli che vuoi."),
    "Cheats from GameHacking.org": (
        "Trucos de GameHacking.org", "GameHacking.orgのチート", "Trapaças do GameHacking.org",
        "Trucchi da GameHacking.org"),
    "{1} cheats from GameHacking.org, as the RiiConnect24 archive had none or could not be reached. Turn on the ones you want.": (
        "{1} trucos de GameHacking.org, porque el archivo de RiiConnect24 no tenía ninguno o no estaba disponible. Activa los que quieras.",
        "RiiConnect24のアーカイブにはなかったか、つながらなかったため、GameHacking.orgからチートを{1}個取得しました。使うものをオンにしてください。",
        "{1} trapaças do GameHacking.org, pois o arquivo do RiiConnect24 não tinha nenhuma ou estava indisponível. Ative as que quiser.",
        "{1} trucchi da GameHacking.org, perché l'archivio di RiiConnect24 non ne aveva o non era disponibile. Attiva quelli che vuoi."),
    "Could not download cheats: {1}": ("No se pudieron descargar los trucos: {1}", "チートをダウンロードできませんでした: {1}",
                                       "Não foi possível baixar as trapaças: {1}", "Impossibile scaricare i trucchi: {1}"),
    "No cheats found online for this game.": ("No se encontraron trucos en línea para este juego.",
                                              "このゲームのチートはオンラインで見つかりませんでした。",
                                              "Nenhuma trapaça encontrada online para este jogo.",
                                              "Nessun trucco trovato online per questo gioco."),
    "Cheats are only applied when this is On.": ("Los trucos solo se aplican si esto está en Sí.",
                                                 "これがオンのときだけチートが使われます。",
                                                 "As trapaças só são aplicadas quando isto está em Sim.",
                                                 "I trucchi si applicano solo quando questo è su Sì."),
    "No game is selected.": ("No hay ningún juego elegido.", "ゲームが選ばれていません。", "Nenhum jogo escolhido.",
                             "Nessun gioco scelto."),
    "No cheat file yet. Choose Download to get one.": ("Aún no hay archivo de trucos. Elige Descargar para obtenerlo.",
                                                       "チートファイルがまだありません。「ダウンロード」で取得できます。",
                                                       "Ainda não há arquivo de trapaças. Escolha Baixar para obter um.",
                                                       "Nessun file di trucchi. Scegli Scarica per ottenerne uno."),
    "No cheat file at {1}": (
        "No hay archivo de trucos en {1}",
        "{1} にチートファイルがありません",
        "Nenhum arquivo de trapaças em {1}",
        "Nessun file di trucchi in {1}"),
    "The cheat file has no cheats in it: {1}": ("El archivo de trucos no tiene trucos: {1}", "チートファイルにチートがありません: {1}",
                                                "O arquivo de trapaças está vazio: {1}", "Il file dei trucchi non ne contiene: {1}"),
    "The cheat file only has cheats for other versions of this game.": (
        "El archivo de trucos solo tiene trucos para otras versiones de este juego.",
        "チートファイルには、このゲームの別のバージョン用のチートしかありません。",
        "O arquivo de trapaças só tem trapaças para outras versões deste jogo.",
        "Il file dei trucchi ha solo trucchi per altre versioni di questo gioco."),

    # Settings
    "Settings": ("Ajustes", "設定", "Configurações", "Impostazioni"),
    "Games": ("Juegos", "ゲーム", "Jogos", "Giochi"),
    "Menu": ("Menú", "メニュー", "Menu", "Menu"),
    "Finding games": ("Buscar juegos", "ゲームを探す", "Procurar jogos", "Trovare i giochi"),
    "Games on the SD card": ("Juegos en la tarjeta SD", "SDカードのゲーム", "Jogos no cartão SD", "Giochi sulla scheda SD"),
    "Look for them": ("Buscarlos", "探す", "Procurar", "Cercali"),
    "Don't look": ("No buscar", "探さない", "Não procurar", "Non cercare"),
    "Don't look: the SD card is not searched for games, GameCube games included. For a setup with all its Wii games on a USB drive; packs, themes and saves on the card still work.": (
        "No buscar: no se buscan juegos en la tarjeta SD, tampoco los de GameCube. Para quien guarda todos sus juegos de Wii en un USB; los packs, temas y partidas de la tarjeta siguen funcionando.",
        "探さない: SDカードからゲームを探しません(ゲームキューブも含む)。WiiのゲームをすべてUSBドライブに置く場合向け。SDカードのパック、テーマ、セーブは使えます。",
        "Não procurar: o cartão SD não é vasculhado atrás de jogos, nem os de GameCube. Para quem guarda todos os jogos de Wii em um USB; packs, temas e saves no cartão continuam funcionando.",
        "Non cercare: la scheda SD non viene cercata per i giochi, nemmeno quelli GameCube. Per chi tiene tutti i giochi Wii su USB; pack, temi e salvataggi sulla scheda funzionano ancora."),
    "Online": ("En línea", "オンライン", "Online", "Online"),
    "More": ("Más", "その他", "Mais", "Altro"),
    "Picture": ("Imagen", "画面", "Imagem", "Immagine"),
    "Other": ("Otros", "その他", "Outros", "Altro"),
    "Language": ("Idioma", "言語", "Idioma", "Lingua"),
    "Wii: {1}": ("Wii: {1}", "Wii: {1}", "Wii: {1}", "Wii: {1}"),
    "Download missing covers": ("Descargar portadas que faltan", "足りないカバーをダウンロード", "Baixar capas que faltam",
                                "Scarica le copertine mancanti"),
    "Missing covers will be downloaded when you go back to Home.": (
        "Las portadas que faltan se descargarán cuando vuelvas a Inicio.",
        "ホームに戻ると、足りないカバーをダウンロードします。",
        "As capas que faltam serão baixadas quando você voltar ao Início.",
        "Le copertine mancanti verranno scaricate quando torni alla Home."),
    "Download all 3D covers": ("Descargar todas las portadas 3D", "すべての3Dパッケージをダウンロード",
        "Baixar todas as capas 3D", "Scarica tutte le copertine 3D"),
    "Downloads a 3D cover for every game.": ("Descarga una portada 3D para cada juego.", "すべてのゲームの3Dパッケージをダウンロードします。",
        "Baixa uma capa 3D para cada jogo.", "Scarica una copertina 3D per ogni gioco."),
    "3D covers for every game will be downloaded when you go back to Home.": ("Las portadas 3D de todos los juegos se descargarán cuando vuelvas a Inicio.", "ホームに戻ると、すべてのゲームの3Dパッケージをダウンロードします。",
        "As capas 3D de todos os jogos serão baixadas quando você voltar ao Início.", "Le copertine 3D di tutti i giochi verranno scaricate quando torni alla Home."),
    "Getting 3D covers: {1} of {2}": ("Descargando portadas 3D: {1} de {2}", "3Dパッケージを取得中: {1}/{2}",
        "Baixando capas 3D: {1} de {2}", "Scaricamento copertine 3D: {1} di {2}"),
    "3D covers are downloaded for every game GameTDB has one for.": ("Se descargaron las portadas 3D de todos los juegos que tienen una en GameTDB.", "GameTDBにあるすべてのゲームの3Dパッケージをダウンロードしました。",
        "As capas 3D de todos os jogos que têm uma no GameTDB foram baixadas.", "Sono state scaricate le copertine 3D di tutti i giochi che ne hanno una su GameTDB."),
    "3D covers stopped: the SD card could not save one. Check that it has free space.": ("Las portadas 3D se detuvieron: la tarjeta SD no pudo guardar una. Comprueba que tenga espacio libre.", "3Dパッケージを止めました: SDカードに保存できませんでした。空き容量を確認してください。",
        "As capas 3D pararam: o cartão SD não conseguiu salvar uma. Verifique se ele tem espaço livre.", "Copertine 3D interrotte: la scheda SD non è riuscita a salvarne una. Controlla che abbia spazio libero."),
    "{1} 3D covers downloaded; {2} got no answer. Press Download all 3D covers again later.": ("{1} portadas 3D descargadas; {2} sin respuesta. Pulsa Descargar todas las portadas 3D más tarde.", "3Dパッケージを{1}件ダウンロードしました。{2}件は応答がありませんでした。あとで「すべての3Dパッケージをダウンロード」をもう一度押してください。",
        "{1} capas 3D baixadas; {2} sem resposta. Aperte Baixar todas as capas 3D de novo mais tarde.", "{1} copertine 3D scaricate; {2} senza risposta. Premi di nuovo Scarica tutte le copertine 3D più tardi."),
    "Update": ("Actualizar", "更新", "Atualizar", "Aggiorna"),
    "Menu IOS": ("IOS del menú", "メニューのIOS", "IOS do menu", "IOS del menu"),
    "Menu IOS: IOS 58 (no d2x cIOS found)": ("IOS del menú: IOS 58 (no hay cIOS d2x)", "メニューのIOS: IOS 58 (d2x cIOSなし)",
                                             "IOS do menu: IOS 58 (nenhum cIOS d2x)", "IOS del menu: IOS 58 (nessun cIOS d2x)"),
    "Find network packs (RiiFS)": ("Buscar packs en red (RiiFS)", "ネットワークのパックを探す (RiiFS)",
                                   "Procurar packs na rede (RiiFS)", "Cerca pacchetti in rete (RiiFS)"),
    "Copy network packs again": ("Copiar de nuevo los packs de red", "ネットワークのパックをもう一度コピー",
                                 "Copiar de novo os packs da rede", "Copia di nuovo i pacchetti in rete"),
    "Resync": ("Resincronizar", "再同期", "Ressincronizar", "Risincronizza"),
    "Look for games again": ("Buscar juegos de nuevo", "ゲームをもう一度探す", "Procurar jogos de novo", "Cerca di nuovo i giochi"),
    "Rescan": ("Buscar", "再検索", "Procurar", "Cerca"),
    "Exit": ("Salir", "終わる", "Sair", "Esci"),
    "Game names follow the language when they are downloaded.": (
        "Los nombres de los juegos siguen el idioma al descargarse.",
        "ゲーム名はダウンロード時にこの言語になります。",
        "Os nomes dos jogos seguem o idioma quando são baixados.",
        "I nomi dei giochi seguono la lingua quando vengono scaricati."),
    "Downloading game names...": ("Descargando nombres de juegos...", "ゲーム名をダウンロードしています...",
                                  "Baixando nomes dos jogos...", "Download dei nomi dei giochi..."),
    "Game names updated.": ("Nombres de juegos actualizados.", "ゲーム名を更新しました。", "Nomes dos jogos atualizados.",
                            "Nomi dei giochi aggiornati."),
    "Could not download game names: {1}": ("No se pudieron descargar los nombres: {1}", "ゲーム名をダウンロードできませんでした: {1}",
                                           "Não foi possível baixar os nomes: {1}", "Impossibile scaricare i nomi: {1}"),
    "Cannot write sd:/riftwii/settings.txt": ("No se puede escribir sd:/riftwii/settings.txt", "sd:/riftwii/settings.txt に書き込めません",
                                              "Não é possível gravar sd:/riftwii/settings.txt", "Impossibile scrivere sd:/riftwii/settings.txt"),
    "Cannot write sd:/riftwii/menu_ios.txt": ("No se puede escribir sd:/riftwii/menu_ios.txt", "sd:/riftwii/menu_ios.txt に書き込めません",
                                              "Não é possível gravar sd:/riftwii/menu_ios.txt", "Impossibile scrivere sd:/riftwii/menu_ios.txt"),
    "The menu runs under the Homebrew Channel's IOS (the default).": (
        "El menú usa el IOS del Homebrew Channel (el predeterminado).",
        "メニューはHomebrew ChannelのIOSで動作します (標準)。",
        "O menu usa o IOS do Homebrew Channel (o padrão).",
        "Il menu usa l'IOS dell'Homebrew Channel (predefinito)."),
    "The menu and every game run under cIOS {1}, so a cIOS with fakemote makes USB DS3/DS4 pads work as Wii Remotes. USB drives in the menu need a base-58 cIOS.": (
        "El menú y todos los juegos usan el cIOS {1}, así un cIOS con fakemote hace que los mandos USB DS3/DS4 funcionen como Wiimotes. Las unidades USB en el menú necesitan un cIOS con base 58.",
        "メニューとすべてのゲームがcIOS {1}で動作するので、fakemote入りのcIOSならUSBのDS3/DS4コントローラーをWiiリモコンとして使えます。メニューでUSBドライブを使うにはベース58のcIOSが必要です。",
        "O menu e todos os jogos usam o cIOS {1}, então um cIOS com fakemote faz controles USB DS3/DS4 funcionarem como Wii Remotes. Unidades USB no menu precisam de um cIOS com base 58.",
        "Il menu e tutti i giochi usano il cIOS {1}, quindi un cIOS con fakemote fa funzionare i controller USB DS3/DS4 come Wii Remote. Le unità USB nel menu richiedono un cIOS con base 58."),
    "Takes effect the next time RiftWii starts.": ("Se aplica la próxima vez que se abra RiftWii.",
                                                   "次にRiftWiiを起動したときに反映されます。",
                                                   "Vale a partir da próxima vez que o RiftWii abrir.",
                                                   "Ha effetto al prossimo avvio di RiftWii."),

    # Launch
    "Starting": ("Iniciando", "起動中", "Iniciando", "Avvio di"),
    "Dumping files from": ("Copiando archivos de", "ファイルをコピー中", "Copiando arquivos de", "Copia dei file da"),
    "The game takes over the screen when it is ready.": ("El juego aparecerá en pantalla cuando esté listo.",
                                                         "準備ができるとゲームの画面に切り替わります。",
                                                         "O jogo aparece na tela quando estiver pronto.",
                                                         "Il gioco apparirà sullo schermo quando è pronto."),
    "Opening the game...": ("Abriendo el juego...", "ゲームを開いています...", "Abrindo o jogo...", "Apertura del gioco..."),
    # What the launch waits for first (a background download).
    "Waiting for a cover download to finish...": (
        "Esperando a que termine la descarga de una portada...", "パッケージ画像のダウンロードが終わるのを待っています...",
        "Esperando o download de uma capa terminar...", "In attesa che finisca il download di una copertina..."),
    "Waiting for a box art download to finish...": (
        "Esperando a que termine la descarga de una caja...", "ケースの画像のダウンロードが終わるのを待っています...",
        "Esperando o download de uma caixa terminar...", "In attesa che finisca il download di una custodia..."),
    "Stopping the theme download...": (
        "Deteniendo la descarga de los temas...", "テーマのダウンロードを止めています...",
        "Parando o download dos temas...", "Interruzione del download dei temi..."),
    "Waiting for the update check to finish...": (
        "Esperando a que termine la búsqueda de actualizaciones...", "アップデートの確認が終わるのを待っています...",
        "Esperando a verificação de atualizações terminar...", "In attesa che finisca il controllo degli aggiornamenti..."),
    # The GameCube adapter (Settings). "Tap" is its name in Japan.
    "GameCube adapter": ("Adaptador de GameCube", "GCコントローラ接続タップ", "Adaptador de GameCube",
                         "Adattatore GameCube"),
    "Test": ("Probar", "テスト", "Testar", "Prova"),
    # First-start tutorial
    "Welcome to RiftWii": ("Te damos la bienvenida a RiftWii", "RiftWiiへようこそ", "Boas-vindas ao RiftWii", "Benvenuto in RiftWii"),
    "RiftWii starts your Wii games with Riivolution-format mods, from the disc, a USB drive or the SD card. Your game files are never changed. This short tour shows the basics.": (
        "RiftWii inicia tus juegos de Wii con mods en formato Riivolution, desde el disco, una unidad USB o la tarjeta SD. Tus archivos de juego nunca se modifican. Este breve recorrido te enseña lo básico.",
        "RiftWiiは、ディスク、USBドライブ、SDカードのWiiゲームを、Riivolution形式のMODつきで起動します。ゲームのファイルは変更されません。このガイドで基本を紹介します。",
        "O RiftWii inicia seus jogos de Wii com mods no formato Riivolution, a partir do disco, de uma unidade USB ou do cartão SD. Os arquivos dos jogos nunca são alterados. Este breve tour mostra o básico.",
        "RiftWii avvia i tuoi giochi Wii con mod in formato Riivolution, dal disco, da un'unità USB o dalla scheda SD. I file dei giochi non vengono mai modificati. Questa breve guida mostra le basi."),
    "Your games": ("Tus juegos", "ゲーム", "Seus jogos", "I tuoi giochi"),
    "Put games in the wbfs or games folder at the top of the SD card or the USB drive (WBFS, ISO or RVZ). A disc in the drive shows up too. Home lists games that have mods first: press 1, or the round button at the bottom left, to see all your games.": (
        "Pon los juegos en la carpeta wbfs o games de la raíz de la tarjeta SD o de la unidad USB (WBFS, ISO o RVZ). También aparece el disco que esté en la unidad. Al principio se muestran los juegos con mods: pulsa 1, o el botón redondo de abajo a la izquierda, para ver todos.",
        "ゲームはSDカードかUSBドライブのwbfsまたはgamesフォルダに入れてください (WBFS、ISO、RVZ)。ドライブのディスクも表示されます。最初はMODがあるゲームだけが表示されます。すべてのゲームを見るには、1か左下の丸いボタンを押してください。",
        "Coloque os jogos na pasta wbfs ou games na raiz do cartão SD ou da unidade USB (WBFS, ISO ou RVZ). O disco na unidade também aparece. No início são mostrados os jogos com mods: aperte 1, ou o botão redondo embaixo à esquerda, para ver todos.",
        "Metti i giochi nella cartella wbfs o games nella radice della scheda SD o dell'unità USB (WBFS, ISO o RVZ). Appare anche il disco nell'unità. All'inizio vengono mostrati i giochi con mod: premi 1, o il pulsante rotondo in basso a sinistra, per vederli tutti."),
    "Buttons": ("Botones", "ボタン", "Botões", "Pulsanti"),
    "Point with the Wii Remote and press A, or use the D-pad. -/+ turn Home pages; Classic and GameCube L/R do too (GameCube: full clicks). Hold L with the D-pad for GameCube letter jumps. On Home, GameCube Z opens Settings and B searches. B goes back on other screens; HOME (GameCube Start) opens the HOME Menu; on a Channels banner, GameCube Start plays the game instead.": (
        "Apunta con el mando de Wii y pulsa A, o usa la cruceta. -/+ pasan las páginas de Inicio; L/R también en Classic y GameCube (pulsa hasta el clic). Mantén L y usa la cruceta para saltar letras con GameCube. En Inicio, Z abre Ajustes y B busca. B vuelve en otras pantallas; HOME (Start en GameCube) abre el menú HOME; en un banner de Canales, Start en GameCube inicia el juego.",
        "WiiリモコンでポイントしてAを押すか、十字ボタンで動かします。ホームでは-/+でページをめくります。クラシックとゲームキューブはL/Rでもめくれます (ゲームキューブはカチッと押す)。Lを押しながら十字ボタンで文字を選びます。ゲームキューブはホームでZで設定、Bで検索。ほかの画面ではBで戻り、HOME (ゲームキューブはStart) でHOMEメニューを開きます。チャンネルのバナーでは、ゲームキューブのStartでゲームをはじめます。",
        "Aponte com o Wii Remote e aperte A, ou use o direcional. -/+ viram as páginas de Início; L/R também no Classic e GameCube (aperte até o clique). Segure L com o direcional para saltar letras no GameCube. Em Início, Z abre Configurações e B busca. B volta em outras telas; HOME (Start no GameCube) abre o menu HOME; em um banner de Canais, Start no GameCube inicia o jogo.",
        "Punta con il telecomando Wii e premi A, o usa la croce direzionale. -/+ cambiano pagina in Home; anche L/R su Classic e GameCube (premi fino allo scatto). Tieni L e usa la croce per saltare lettere su GameCube. In Home, Z apre Impostazioni e B cerca. B torna indietro nelle altre schermate; HOME (Start su GameCube) apre il menu HOME; su un banner di Canali, Start su GameCube avvia il gioco."),
    "You're all set": ("Todo listo", "準備完了", "Tudo pronto", "Tutto pronto"),
    "Next": ("Siguiente", "次へ", "Próximo", "Avanti"),
    "Skip": ("Omitir", "スキップ", "Pular", "Salta"),
    "Let's go": ("¡Vamos!", "はじめる", "Vamos lá", "Iniziamo"),
    "Tutorial": ("Tutorial", "チュートリアル", "Tutorial", "Tutorial"),
    "Show": ("Ver", "表示", "Ver", "Mostra"),
    "Credits and license": ("Créditos y licencia", "クレジットとライセンス", "Créditos e licença", "Riconoscimenti e licenza"),
    "The credits could not be unpacked. NOTICE.md, in the source and in each release, lists every piece of RiftWii with its origin and license.": (
        "No se pudieron desempaquetar los créditos. NOTICE.md, en el código fuente y en cada versión, enumera cada parte de RiftWii con su origen y licencia.",
        "クレジットを展開できませんでした。ソースと各リリースにあるNOTICE.mdに、RiftWiiの各部分の出どころとライセンスが載っています。",
        "Não foi possível descompactar os créditos. O NOTICE.md, no código-fonte e em cada versão, lista cada parte do RiftWii com a sua origem e licença.",
        "Impossibile estrarre i riconoscimenti. NOTICE.md, nel codice sorgente e in ogni versione, elenca ogni parte di RiftWii con la sua origine e licenza."),
    "View": ("Ver", "表示", "Ver", "Vedi"),
    "A GameCube game goes in a folder of its own, as usb:/games/<its ID>/game.iso.": (
        "Un juego de GameCube va en su propia carpeta, como usb:/games/<su ID>/game.iso.",
        "ゲームキューブのゲームは専用のフォルダに、usb:/games/<ID>/game.isoとして入れます。",
        "Um jogo de GameCube vai numa pasta própria, como usb:/games/<seu ID>/game.iso.",
        "Un gioco GameCube va in una cartella tutta sua, come usb:/games/<il suo ID>/game.iso."),
    "Adapter: working": ("Adaptador: funcionando", "接続タップ：動作中", "Adaptador: funcionando", "Adattatore: funziona"),
    "Adapter: working. For rumble, plug in its gray USB plug too.": (
        "Adaptador: funcionando. Para la vibración, conecta también su enchufe USB gris.",
        "接続タップ：動作中。振動には灰色のUSBプラグもつないでください。",
        "Adaptador: funcionando. Para a vibração, conecte também o plugue USB cinza.",
        "Adattatore: funziona. Per la vibrazione, collega anche la sua spina USB grigia."),
    "Adapter: starting...": ("Adaptador: iniciando...", "接続タップ：準備中...", "Adaptador: iniciando...",
                             "Adattatore: avvio..."),
    "Adapter: another program is using it, waiting": (
        "Adaptador: otro programa lo está usando, esperando",
        "接続タップ：ほかのプログラムが使っています。待っています",
        "Adaptador: outro programa está usando, aguardando",
        "Adattatore: lo usa un altro programma, in attesa"),
    # {1} IOS's error number.
    "Adapter: it did not answer ({1}), trying again": (
        "Adaptador: no respondió ({1}), reintentando",
        "接続タップ：応答がありません（{1}）。もう一度ためします",
        "Adaptador: não respondeu ({1}), tentando de novo",
        "Adattatore: nessuna risposta ({1}), nuovo tentativo"),
    "Adapter: not found. Plug in its black USB plug.": (
        "Adaptador: no encontrado. Conecta su enchufe USB negro.",
        "接続タップ：見つかりません。黒いUSBプラグをつないでください。",
        "Adaptador: não encontrado. Conecte o plugue USB preto.",
        "Adattatore: non trovato. Collega la spina USB nera."),
    "Press buttons on a controller in the adapter, or on a USB pad, to see them here. In a game that supports the GameCube controller, they fill the ports that have no controller plugged in.": (
        "Pulsa botones en un mando conectado al adaptador, o en un mando USB, para verlos aquí. En un juego compatible con el mando de GameCube, ocupan los puertos que no tienen ningún mando conectado.",
        "接続タップにつないだコントローラやUSBコントローラのボタンを押すと、ここに表示されます。ゲームキューブコントローラに対応したゲームでは、何もつながっていないポートに入ります。",
        "Aperte botões em um controle ligado ao adaptador, ou em um controle USB, para vê-los aqui. Em um jogo compatível com o controle de GameCube, eles ocupam as portas sem nenhum controle conectado.",
        "Premi i pulsanti di un controller collegato all'adattatore, o di un controller USB, per vederli qui. In un gioco che supporta il controller GameCube, occupano le porte senza nessun controller collegato."),
    # {1} the IOS number.
    "This IOS has no USB HID (IOS{1}). Choose IOS 58 or a d2x cIOS as the Menu IOS.": (
        "Este IOS no tiene USB HID (IOS{1}). Elige IOS 58 o un cIOS d2x como IOS del menú.",
        "このIOSにはUSB HIDがありません（IOS{1}）。メニューのIOSにIOS 58かd2x cIOSを選んでください。",
        "Este IOS não tem USB HID (IOS{1}). Escolha o IOS 58 ou um cIOS d2x como IOS do menu.",
        "Questo IOS non ha USB HID (IOS{1}). Scegli l'IOS 58 o un cIOS d2x come IOS del menu."),
    # {1} 1 to 4.
    "Port {1}": ("Puerto {1}", "ポート{1}", "Porta {1}", "Porta {1}"),
    "nothing plugged in": ("nada conectado", "未接続", "nada conectado", "niente collegato"),
    # Settings: what a row does, shown when it takes the focus.
    # Update check
    "Check": ("Buscar", "確認", "Procurar", "Cerca"),
    "Asking GitHub...": ("Consultando GitHub...", "GitHubに問い合わせています...", "Consultando o GitHub...", "Chiedo a GitHub..."),
    "RiftWii {1} is out: {2}": ("Ya salió RiftWii {1}: {2}", "RiftWii {1}が出ています: {2}", "Saiu a RiftWii {1}: {2}", "È uscita RiftWii {1}: {2}"),
    "RiftWii {1} is the newest version.": ("RiftWii {1} es la versión más reciente.", "RiftWii {1}が最新バージョンです。",
                                           "A RiftWii {1} é a versão mais recente.", "RiftWii {1} è la versione più recente."),
    "Could not check: {1}": ("No se pudo comprobar: {1}", "確認できませんでした: {1}", "Não foi possível verificar: {1}",
                             "Impossibile controllare: {1}"),
    # Favourites
    "Favourites": ("Favoritos", "お気に入り", "Favoritos", "Preferiti"),
    "Favourite": ("Favorito", "お気に入り", "Favorito", "Preferito"),
    "No favourite is on these drives. Mark games on their page. Press 1 for all games.": (
        "No hay ningún favorito en estas unidades. Márcalos en la página del juego. Pulsa 1 para ver todos.",
        "これらのドライブにお気に入りはありません。ゲームのページで登録できます。1ですべてのゲームを表示します。",
        "Nenhum favorito nestas unidades. Marque os jogos na página deles. Aperte 1 para ver todos.",
        "Nessun preferito su queste unità. Segna i giochi nella loro pagina. Premi 1 per vederli tutti."),
    "Could not save the settings to the SD card.": (
        "No se pudieron guardar los ajustes en la tarjeta SD.",
        "設定をSDカードに保存できませんでした。",
        "Não foi possível salvar as configurações no cartão SD.",
        "Impossibile salvare le impostazioni sulla scheda SD."),
    # Video mode, game language, game cIOS
    "Video mode": ("Modo de vídeo", "映像モード", "Modo de vídeo", "Modalità video"),
    "Game language": ("Idioma del juego", "ゲームの言語", "Idioma do jogo", "Lingua del gioco"),
    "The console's": ("El de la consola", "本体の設定", "O do console", "Quella della console"),
    "Automatic": ("Automático", "自動", "Automático", "Automatico"),
    "Japanese": ("Japonés", "日本語", "Japonês", "Giapponese"),
    "English": ("Inglés", "英語", "Inglês", "Inglese"),
    "German": ("Alemán", "ドイツ語", "Alemão", "Tedesco"),
    "French": ("Francés", "フランス語", "Francês", "Francese"),
    "Spanish": ("Español", "スペイン語", "Espanhol", "Spagnolo"),
    "Italian": ("Italiano", "イタリア語", "Italiano", "Italiano"),
    "Dutch": ("Neerlandés", "オランダ語", "Holandês", "Olandese"),
    "Chinese (simplified)": ("Chino (simplificado)", "中国語 (簡体字)", "Chinês (simplificado)", "Cinese (semplificato)"),
    "Chinese (traditional)": ("Chino (tradicional)", "中国語 (繁体字)", "Chinês (tradicional)", "Cinese (tradizionale)"),
    "Korean": ("Coreano", "韓国語", "Coreano", "Coreano"),
    "The TV signal the game sends. PAL 50 Hz needs a TV that takes it, 480p a component cable.": (
        "La señal de TV que envía el juego. PAL 50 Hz necesita una TV que lo admita; 480p, un cable de componentes.",
        "ゲームが出す映像信号です。PAL 50 Hzには対応したテレビが、480pにはコンポーネントケーブルが必要です。",
        "O sinal de TV que o jogo envia. PAL 50 Hz precisa de uma TV compatível; 480p, de um cabo componente.",
        "Il segnale TV che il gioco invia. PAL 50 Hz richiede una TV che lo supporti, 480p un cavo component."),
    "Online server": ("Servidor en línea", "オンラインサーバー", "Servidor online", "Server online"),
    "Home tiles": ("Casillas de inicio", "ホームの表示", "Blocos do início", "Riquadri della home"),
    "Covers": ("Portadas", "パッケージ", "Capas", "Copertine"),
    "Names": ("Nombres", "名前", "Nomes", "Nomi"),
    "Shelf": ("Estante", "棚", "Estante", "Scaffale"),
    "Carousel": ("Carrusel", "カルーセル", "Carrossel", "Carosello"),
    "Plays with": ("Se juega con", "対応コントローラー", "Joga-se com", "Si gioca con"),
    "3D covers": ("Portadas 3D", "3Dパッケージ", "Capas 3D", "Copertine 3D"),
    "Channels": ("Canales", "チャンネル", "Canais", "Canali"),
    # Channel corners (Settings, the Channels view)
    "Channel corners": ("Esquinas de los canales", "チャンネルの角", "Cantos dos canais", "Angoli dei canali"),
    "Square corners": ("Esquinas rectas", "四角い角", "Cantos retos", "Angoli squadrati"),
    "Slightly round": ("Algo redondeadas", "少し丸い角", "Pouco arredondados", "Poco arrotondati"),
    "Round corners": ("Esquinas redondas", "丸い角", "Cantos redondos", "Angoli arrotondati"),
    "Extra round": ("Muy redondeadas", "もっと丸い角", "Bem arredondados", "Molto arrotondati"),
    "Grid spacing": ("Espaciado de la cuadrícula", "タイルの間隔", "Espaçamento da grade", "Spaziatura della griglia"),
    "Roomy": ("Amplio", "ゆったり", "Amplo", "Ampio"),
    "Widescreen menu": ("Menú panorámico", "ワイド画面メニュー", "Menu widescreen", "Menu panoramico"),
    "Screen size": ("Tamaño en pantalla", "画面の大きさ", "Tamanho na tela", "Dimensione sullo schermo"),
    "Custom (no wfc_domain set)": (
        "Personalizado (sin wfc_domain)", "カスタム（wfc_domain未設定）", "Personalizado (sem wfc_domain)",
        "Personalizzato (wfc_domain non impostato)"),
    # Covers (Home's status line and the game page's Cover row)
    "Getting covers: {1} left": (
        "Descargando portadas de GameTDB: faltan {1}",
        "GameTDBからカバーを取得中: 残り{1}",
        "Baixando capas do GameTDB: faltam {1}",
        "Scaricamento copertine da GameTDB: ne mancano {1}"),
    "Covers could not be downloaded ({1}). To try again, use Settings > Online > Download missing covers.": (
        "No se pudieron descargar las portadas ({1}). Para volver a intentarlo, usa Ajustes > En línea > Descargar portadas que faltan.",
        "カバーをダウンロードできませんでした ({1})。設定 > オンライン > 足りないカバーをダウンロード でもう一度試せます。",
        "Não foi possível baixar as capas ({1}). Para tentar de novo, use Configurações > Online > Baixar capas que faltam.",
        "Impossibile scaricare le copertine ({1}). Per riprovare, usa Impostazioni > Online > Scarica le copertine mancanti."),
    "Cover": ("Portada", "カバー", "Capa", "Copertina"),
    "Download again": ("Volver a descargar", "もう一度ダウンロード", "Baixar de novo", "Scarica di nuovo"),
    "GameTDB cover": (
        "Portada de GameTDB",
        "GameTDBのカバー",
        "Capa do GameTDB",
        "Copertina di GameTDB"),
    "Choose cover": (
        "Elegir portada",
        "カバーを選ぶ",
        "Escolher capa",
        "Scegli copertina"),
    "Second cover": (
        "Segunda portada",
        "2枚目のカバー",
        "Segunda capa",
        "Seconda copertina"),
    "The mod's cover": ("La portada del mod", "MODのカバー", "A capa do mod", "La copertina della mod"),
    "Third cover": ("Tercera portada", "3枚目のカバー", "Terceira capa", "Terza copertina"),
    "Fourth cover": ("Cuarta portada", "4枚目のカバー", "Quarta capa", "Quarta copertina"),
    "First": (
        "Primera",
        "1つ目",
        "Primeira",
        "Prima"),
    "Second": (
        "Segunda",
        "2つ目",
        "Segunda",
        "Seconda"),
    "GameTDB has only one cover for this game.": (
        "GameTDB solo tiene una portada para este juego.",
        "GameTDBにあるこのゲームのカバーは1つだけです。",
        "O GameTDB tem só uma capa para este jogo.",
        "GameTDB ha una sola copertina per questo gioco."),
    "Downloading the cover...": ("Descargando la portada...", "カバーをダウンロード中...", "Baixando a capa...", "Scaricamento della copertina..."),
    "Cover downloaded.": ("Portada descargada.", "カバーをダウンロードしました。", "Capa baixada.", "Copertina scaricata."),
    "GameTDB has no cover for this game.": (
        "GameTDB no tiene portada para este juego.",
        "GameTDBにはこのゲームのカバーがありません。",
        "O GameTDB não tem capa para este jogo.",
        "GameTDB non ha una copertina per questo gioco."),
    "Could not download the cover: {1}": (
        "No se pudo descargar la portada: {1}",
        "カバーをダウンロードできませんでした: {1}",
        "Não foi possível baixar a capa: {1}",
        "Impossibile scaricare la copertina: {1}"),
    # Menu sounds (Settings)
    "Menu sounds": ("Sonidos del menú", "メニューの音", "Sons do menu", "Suoni del menu"),
    "Normal": ("Normal", "標準", "Normal", "Normale"),
    "Quiet": ("Bajo", "小さめ", "Baixo", "Bassi"),
    # Return to RiftWii (Settings)
    "Quitting a game": ("Al salir del juego", "ゲームをやめるとき", "Ao sair do jogo", "Uscita dal gioco"),
    "Back to RiftWii": ("Volver a RiftWii", "RiftWiiに戻る", "Voltar ao RiftWii", "Torna a RiftWii"),
    # Menu music (Settings)
    "Menu music": ("Música del menú", "メニューの音楽", "Música do menu", "Musica del menu"),
    "In-game screenshots": ("Capturas en el juego", "ゲーム中のスクリーンショット", "Capturas no jogo", "Screenshot nel gioco"),
    "Launch music": ("Música al iniciar", "起動中の音楽", "Música ao iniciar", "Musica all'avvio"),
    "Keep playing": ("Seguir sonando", "流し続ける", "Continuar tocando", "Continua a suonare"),
    "Fade out": ("Desvanecer", "フェードアウト", "Diminuir aos poucos", "Dissolvenza"),
    "The Channels view already plays a game's banner music on its banner screen.": (
        "La vista Canales ya reproduce la música del banner de un juego en su pantalla del banner.",
        "チャンネル表示では、バナー画面でゲームのバナーの音楽がすでに流れます。",
        "A vista Canais já toca a música do banner de um jogo na tela do banner.",
        "La vista Canali riproduce già la musica del banner di un gioco nella sua schermata del banner."),
    "Disc art": ("Imagen del disco", "ディスクの画像", "Imagem do disco", "Immagine del disco"),
    "On a Wii U the GameCube adapter may only work in game from the lower back USB port.": (
        "En una Wii U, puede que el adaptador de GameCube solo funcione en el juego desde el puerto USB trasero de abajo.",
        "Wii Uでは、ゲーム中にゲームキューブアダプターが動くのは背面の下のUSBポートだけのことがあります。",
        "No Wii U, o adaptador de GameCube pode funcionar no jogo só pela porta USB traseira de baixo.",
        "Su Wii U l'adattatore GameCube potrebbe funzionare in gioco solo dalla porta USB posteriore in basso."),
    # A game that needs nearly all of MEM2, from an RVZ with big blocks: {1}
    # the block size in KiB, {2} what the RVZ's reader takes in game, in KB.
    "This game needs nearly all of the Wii's memory, and this RVZ's {1} KiB blocks take about {2} KB of it in game: Newer Super Mario Bros. Wii crashed that way. If it crashes, convert the RVZ again in Dolphin with a block size of 32 KiB.": (
        "Este juego necesita casi toda la memoria de la Wii, y los bloques de {1} KiB de este RVZ ocupan unos {2} KB durante el juego: así se colgaba Newer Super Mario Bros. Wii. Si se cuelga, vuelve a convertir el RVZ en Dolphin con un tamaño de bloque de 32 KiB.",
        "このゲームはWiiのメモリをほぼすべて使います。このRVZの{1} KiBのブロックはゲーム中に約{2} KBを使うため、Newer Super Mario Bros. Wiiはこれで止まりました。止まる場合は、DolphinでRVZをブロックサイズ32 KiBで変換し直してください。",
        "Este jogo precisa de quase toda a memória do Wii, e os blocos de {1} KiB deste RVZ ocupam cerca de {2} KB dela durante o jogo: foi assim que o Newer Super Mario Bros. Wii travou. Se travar, converta o RVZ de novo no Dolphin com um tamanho de bloco de 32 KiB.",
        "Questo gioco usa quasi tutta la memoria del Wii, e i blocchi da {1} KiB di questo RVZ ne occupano circa {2} KB durante il gioco: Newer Super Mario Bros. Wii si bloccava così. Se si blocca, riconverti l'RVZ in Dolphin con una dimensione dei blocchi di 32 KiB."),
    # Packs on USB
    "Packs on USB are experimental; if it fails, copy them to SD.": (
        "Los packs en USB son experimentales; si falla, cópialos a la SD.",
        "USBのパックは試験的な機能です。うまくいかない場合はSDにコピーしてください。",
        "Packs no USB são experimentais; se falhar, copie-os para o SD.",
        "I pacchetti su USB sono sperimentali; se non funziona, copiali sulla SD."),
    # A GameCube game from an RVZ: the note at Start, and before check_rvz's
    # reasons (in English, as a Wii game's) when it plays at the player's risk.
    "RVZ is experimental for GameCube games; if it fails, use an ISO copy.": (
        "El RVZ es experimental para los juegos de GameCube; si falla, usa una copia ISO.",
        "GameCubeのゲームのRVZは試験的な機能です。うまくいかない場合はISOのコピーを使ってください。",
        "O RVZ é experimental para jogos de GameCube; se falhar, use uma cópia ISO.",
        "L'RVZ è sperimentale per i giochi GameCube; se non funziona, usa una copia ISO."),
    "Play at your own risk:": (
        "Juega bajo tu propia responsabilidad:",
        "自己責任でプレイしてください:",
        "Jogue por sua conta e risco:",
        "Gioca a tuo rischio:"),
    # CTGP Revolution started natively (its files set up on the card): offline only.
    "CTGP Revolution starts offline only from RiftWii: online and LAN play are off, and the ghosts you save can't be uploaded.": (
        "CTGP Revolution se inicia sin conexión desde RiftWii: el juego en línea y en LAN están desactivados, y los fantasmas que guardes no se pueden subir.",
        "RiftWiiからのCTGP Revolutionはオフライン専用です。オンラインとLANのプレイはオフで、保存したゴーストはアップロードできません。",
        "O CTGP Revolution inicia só offline pelo RiftWii: o jogo online e em LAN ficam desligados, e os fantasmas que você salvar não podem ser enviados.",
        "CTGP Revolution si avvia solo offline da RiftWii: il gioco online e in LAN è disattivato, e i fantasmi che salvi non si possono caricare."),
    "CTGP-R's channel (sd:/apps/ctgpr/boot.dol) is missing, so nothing was started. Put CTGP-R's apps/ctgpr folder on the SD card.": (
        "Falta el canal de CTGP-R (sd:/apps/ctgpr/boot.dol), así que no se inició nada. Pon la carpeta apps/ctgpr de CTGP-R en la tarjeta SD.",
        "CTGP-Rのチャンネル（sd:/apps/ctgpr/boot.dol）がないため、何も起動しませんでした。CTGP-Rのapps/ctgprフォルダをSDカードに入れてください。",
        "O canal do CTGP-R (sd:/apps/ctgpr/boot.dol) está faltando, então nada foi iniciado. Coloque a pasta apps/ctgpr do CTGP-R no cartão SD.",
        "Manca il canale di CTGP-R (sd:/apps/ctgpr/boot.dol), quindi non è stato avviato nulla. Metti la cartella apps/ctgpr di CTGP-R nella scheda SD."),
    "CTGP-R's settings file (sd:/ctgpr/config.ini) could not be written, so nothing was started. Check that the SD card is not locked or full.": (
        "No se pudo escribir el archivo de ajustes de CTGP-R (sd:/ctgpr/config.ini), así que no se inició nada. Comprueba que la tarjeta SD no esté bloqueada ni llena.",
        "CTGP-Rの設定ファイル（sd:/ctgpr/config.ini）を書き込めなかったため、何も起動しませんでした。SDカードのロックや空き容量を確認してください。",
        "Não foi possível gravar o arquivo de ajustes do CTGP-R (sd:/ctgpr/config.ini), então nada foi iniciado. Verifique se o cartão SD não está bloqueado nem cheio.",
        "Impossibile scrivere il file delle impostazioni di CTGP-R (sd:/ctgpr/config.ini), quindi non è stato avviato nulla. Controlla che la scheda SD non sia bloccata né piena."),
    "CTGP-R can't start Mario Kart Wii from the SD card, because CTGP-R uses the SD card for its own files. Put Mario Kart Wii on a USB drive, or use the disc.": (
        "CTGP-R no puede iniciar Mario Kart Wii desde la tarjeta SD, porque CTGP-R usa la tarjeta SD para sus propios archivos. Pon Mario Kart Wii en una unidad USB o usa el disco.",
        "CTGP-RはSDカードを自分のファイルに使うため、SDカードからマリオカートWiiを起動できません。マリオカートWiiをUSBドライブに入れるか、ディスクを使ってください。",
        "O CTGP-R não consegue iniciar o Mario Kart Wii pelo cartão SD, porque o CTGP-R usa o cartão SD para os próprios arquivos. Coloque o Mario Kart Wii em uma unidade USB ou use o disco.",
        "CTGP-R non può avviare Mario Kart Wii dalla scheda SD, perché CTGP-R usa la scheda SD per i propri file. Metti Mario Kart Wii su un'unità USB o usa il disco."),
    # Mods where they cannot work (refused at Start). {1} is a folder like
    # "usb:/Project+", maybe followed by the piece below.
    " (and {1} more)": (" (y {1} más)", " (ほか{1}件)", " (e mais {1})", " (e altri {1})"),
    "Code builds on the USB drive won't work. Move {1} to the SD card.": (
        "Las builds de códigos en el USB no funcionan. Mueve {1} a la SD.",
        "USBドライブのコードビルドは動きません。{1}をSDカードに移してください。",
        "Builds de códigos no USB não funcionam. Mova {1} para o SD.",
        "Le build di codici sull'unità USB non funzionano. Sposta {1} sulla SD."),
    "This won't work: code builds like Project+ have to be on the SD card, not the USB drive. Move {1} to the same spot on your SD card and try again. Your games can stay on USB.": (
        "Así no va a funcionar: las builds de códigos como Project+ tienen que estar en la SD, no en el USB. Mueve {1} al mismo sitio de tu SD y vuelve a intentarlo. Los juegos pueden seguir en el USB.",
        "このままでは動きません。Project+などのコードビルドはUSBドライブではなくSDカードに置く必要があります。{1}をSDカードの同じ場所に移して、もう一度試してください。ゲームはUSBのままで大丈夫です。",
        "Assim não vai funcionar: builds de códigos como o Project+ precisam estar no SD, não no USB. Mova {1} para o mesmo lugar no seu SD e tente de novo. Os jogos podem ficar no USB.",
        "Così non funziona: le build di codici come Project+ devono stare sulla SD, non sull'unità USB. Sposta {1} nello stesso punto della SD e riprova. I giochi possono restare su USB."),
    "This SD card ({1} GB) is too big for code builds. Make an SD image.": (
        "Esta SD ({1} GB) es demasiado grande para las builds de códigos. Crea una imagen SD.",
        "このSDカード({1} GB)はコードビルドには大きすぎます。SDイメージを作ってください。",
        "Este SD ({1} GB) é grande demais para builds de códigos. Crie uma imagem SD.",
        "Questa SD ({1} GB) è troppo grande per le build di codici. Crea un'immagine SD."),
    "This won't work: this SD card is bigger than 32 GB ({1} GB, SDXC), and Brawl only reads SD cards up to 32 GB, so the build's files never load. Pick \"Make an SD image...\" under the build on the Mods page: the game then reads a small card inside a file on this one. Or copy the build to a 32 GB or smaller card.": (
        "Así no va a funcionar: esta SD tiene más de 32 GB ({1} GB, SDXC) y Brawl solo lee tarjetas SD de hasta 32 GB, así que los archivos de la build nunca se cargan. Elige \"Crear una imagen SD...\" bajo la build en la página de Mods: el juego leerá entonces una tarjeta pequeña dentro de un archivo de esta. O copia la build a una tarjeta de 32 GB o menos.",
        "このままでは動きません。このSDカードは32 GBより大きく({1} GB、SDXC)、ブロールは32 GBまでのSDカードしか読めないため、ビルドのファイルが読み込まれません。MODページでビルドの下の「SDイメージを作る...」を選ぶと、ゲームはこのカードの中のファイルにある小さなカードを読みます。または32 GB以下のカードにビルドをコピーしてください。",
        "Assim não vai funcionar: este SD tem mais de 32 GB ({1} GB, SDXC) e o Brawl só lê cartões SD de até 32 GB, então os arquivos da build nunca carregam. Escolha \"Criar uma imagem SD...\" sob a build na página de Mods: o jogo passa a ler um cartão pequeno dentro de um arquivo deste. Ou copie a build para um cartão de 32 GB ou menos.",
        "Così non funziona: questa SD supera i 32 GB ({1} GB, SDXC) e Brawl legge solo schede SD fino a 32 GB, quindi i file della build non vengono mai caricati. Scegli \"Crea un'immagine SD...\" sotto la build nella pagina Mod: il gioco leggerà una piccola scheda dentro un file di questa. Oppure copia la build su una scheda da 32 GB o meno."),
    "Code builds need the game on USB or disc, not the SD card.": (
        "Las builds de códigos necesitan el juego en USB o en disco, no en la SD.",
        "コードビルドはSDカードではなく、USBかディスクのゲームで遊んでください。",
        "Builds de códigos precisam do jogo no USB ou no disco, não no SD.",
        "Le build di codici vogliono il gioco su USB o su disco, non sulla SD."),
    "This won't work: code builds like Project+ read the SD card while you play, so the game can't be on the SD card too. Put it on a USB drive, use the disc, or pick \"Make an SD image...\" under the build on the Mods page.": (
        "Así no va a funcionar: las builds de códigos como Project+ leen la SD mientras juegas, así que el juego no puede estar también en la SD. Ponlo en un USB, usa el disco o elige \"Crear una imagen SD...\" bajo la build en la página de Mods.",
        "このままでは動きません。Project+などのコードビルドはプレイ中にSDカードを読むので、ゲームをSDカードに置くことはできません。USBドライブに入れるか、ディスクを使うか、MODページでビルドの下の「SDイメージを作る...」を選んでください。",
        "Assim não vai funcionar: builds de códigos como o Project+ leem o SD enquanto você joga, então o jogo não pode estar no SD também. Coloque-o num USB, use o disco ou escolha \"Criar uma imagem SD...\" sob a build na página de Mods.",
        "Così non funziona: le build di codici come Project+ leggono la SD mentre giochi, quindi il gioco non può stare anche sulla SD. Mettilo su un'unità USB, usa il disco o scegli \"Crea un'immagine SD...\" sotto la build nella pagina Mod."),
    "Make an SD image...": ("Crear una imagen SD...", "SDイメージを作る...", "Criar uma imagem SD...", "Crea un'immagine SD..."),
    "{1} is on the USB drive: the game has to be there too.": (
        "{1} está en el USB: el juego también tiene que estar ahí.",
        "{1}はUSBドライブにあります。ゲームもUSBドライブに置いてください。",
        "{1} está no USB: o jogo também precisa estar lá.",
        "{1} è sull'unità USB: anche il gioco deve stare lì."),
    "This won't work: {1} is on the USB drive, and RiftWii reads the USB drive during a game only when the game is on it too. Put the game on the USB drive, or put {1} in the riftwii folder on your SD card.": (
        "Así no va a funcionar: {1} está en el USB, y RiftWii solo lee el USB durante una partida cuando el juego también está en él. Pon el juego en el USB, o pon {1} en la carpeta riftwii de tu SD.",
        "このままでは動きません。{1}はUSBドライブにありますが、RiftWiiがゲーム中にUSBドライブを読むのは、ゲームもUSBドライブにあるときだけです。ゲームをUSBドライブに置くか、{1}をSDカードのriftwiiフォルダーに入れてください。",
        "Assim não vai funcionar: {1} está no USB, e a RiftWii só lê o USB durante o jogo quando o jogo também está nele. Coloque o jogo no USB, ou coloque {1} na pasta riftwii do seu SD.",
        "Così non funziona: {1} è sull'unità USB, e RiftWii legge l'unità USB durante una partita solo se anche il gioco è lì. Metti il gioco sull'unità USB, oppure metti {1} nella cartella riftwii della SD."),
    # Updates (the pop-ups at start, and the Settings row)
    "Updating RiftWii": ("Actualizando RiftWii", "RiftWiiを更新しています", "Atualizando a RiftWii", "Aggiornamento di RiftWii"),
        "RiftWii {1} is out. Installing it now; this takes a few minutes.": (
        "Ya salió RiftWii {1}. Se está instalando; tarda unos minutos.",
        "RiftWii {1}が出ています。インストールしています。数分かかります。",
        "Saiu a RiftWii {1}. Instalando agora; leva alguns minutos.",
        "È uscita RiftWii {1}. La sto installando; ci vogliono alcuni minuti."),
    # {1} megabytes so far, {2} megabytes in all.
    "Downloading RiftWii ({1} of {2} MB)": (
        "Descargando RiftWii ({1} de {2} MB)", "RiftWiiをダウンロード中 ({1} / {2} MB)",
        "Baixando a RiftWii ({1} de {2} MB)", "Scaricamento di RiftWii ({1} di {2} MB)"),
    "Downloading RiftWii...": (
        "Descargando RiftWii...", "RiftWiiをダウンロード中...", "Baixando a RiftWii...", "Scaricamento di RiftWii..."),
    "Downloading plugins ({1} of {2} MB)": (
        "Descargando complementos ({1} de {2} MB)", "プラグインをダウンロード中 ({1} / {2} MB)",
        "Baixando plugins ({1} de {2} MB)", "Scaricamento dei plugin ({1} di {2} MB)"),
    "Downloading plugins...": (
        "Descargando complementos...", "プラグインをダウンロード中...", "Baixando plugins...", "Scaricamento dei plugin..."),
    "Checking the download...": (
        "Comprobando la descarga...", "ダウンロードを確認中...", "Verificando o download...", "Controllo del download..."),
    "Writing to the SD card...": (
        "Escribiendo en la tarjeta SD...", "SDカードに書き込み中...", "Gravando no cartão SD...", "Scrittura sulla scheda SD..."),
    "Update failed": ("La actualización falló", "更新に失敗しました", "A atualização falhou", "Aggiornamento non riuscito"),
    # {1} the new version, {2} why, {3} where to get it.
    "RiftWii {1} could not be installed: {2}. This version keeps working; the new one is at {3}": (
        "No se pudo instalar RiftWii {1}: {2}. Esta versión sigue funcionando; la nueva está en {3}",
        "RiftWii {1}をインストールできませんでした: {2}。このバージョンはそのまま使えます。新しいものは{3}にあります",
        "Não foi possível instalar a RiftWii {1}: {2}. Esta versão continua funcionando; a nova está em {3}",
        "Impossibile installare RiftWii {1}: {2}. Questa versione continua a funzionare; la nuova è su {3}"),
    "OK": ("Aceptar", "OK", "OK", "OK"),
    "RiftWii updated": ("RiftWii actualizada", "RiftWiiを更新しました", "RiftWii atualizada", "RiftWii aggiornata"),
    # {1} the new version, {2} where it was written.
    "RiftWii {1} is installed ({2}). Restart RiftWii now to use it?": (
        "RiftWii {1} está instalada ({2}). ¿Reiniciar RiftWii ahora para usarla?",
        "RiftWii {1}をインストールしました ({2})。今RiftWiiを再起動して使いますか?",
        "A RiftWii {1} está instalada ({2}). Reiniciar a RiftWii agora para usá-la?",
        "RiftWii {1} è installata ({2}). Riavviare RiftWii ora per usarla?"),
    "Later": ("Más tarde", "あとで", "Depois", "Più tardi"),
    "RiftWii {1} is installed. Start RiftWii again to use it.": (
        "RiftWii {1} está instalada. Inicia RiftWii de nuevo para usarla.",
        "RiftWii {1}をインストールしました。使うにはRiftWiiをもう一度起動してください。",
        "A RiftWii {1} está instalada. Inicie a RiftWii de novo para usá-la.",
        "RiftWii {1} è installata. Avvia di nuovo RiftWii per usarla."),
    "Update available": ("Actualización disponible", "更新があります", "Atualização disponível", "Aggiornamento disponibile"),
    # {1} the new version, {2} this one.
    "Not now": ("Ahora no", "今はしない", "Agora não", "Non ora"),
    "Are you sure?": ("¿Seguro?", "よろしいですか?", "Tem certeza?", "Sei sicuro?"),
    "No release is out yet. This is RiftWii {1}.": (
        "Aún no ha salido ninguna versión. Esta es RiftWii {1}.",
        "まだリリースはありません。これはRiftWii {1}です。",
        "Ainda não saiu nenhuma versão. Esta é a RiftWii {1}.",
        "Non è ancora uscita nessuna versione. Questa è RiftWii {1}."),
    # Drive and SD card problems (pop-ups at start)
    "SD card: {1}": ("Tarjeta SD: {1}", "SDカード: {1}", "Cartão SD: {1}", "Scheda SD: {1}"),
    "USB drive: {1}": ("Unidad USB: {1}", "USBドライブ: {1}", "Unidade USB: {1}", "Unità USB: {1}"),
    "Drive problem": ("Problema con una unidad", "ドライブの問題", "Problema em uma unidade", "Problema con un'unità"),
    "Wii U drive": ("Unidad de Wii U", "Wii Uのドライブ", "Unidade do Wii U", "Unità della Wii U"),
    "USB: a Wii U drive (RiftWii leaves it alone)": ("USB: una unidad de Wii U (RiftWii no la usa)", "USB: Wii Uのドライブ(RiftWiiは使いません)", "USB: uma unidade do Wii U (o RiftWii não a usa)", "USB: un'unità della Wii U (RiftWii non la usa)"),
    "USB: Dragon Quest X's drive": ("USB: la unidad de Dragon Quest X", "USB: ドラゴンクエストXのドライブ", "USB: a unidade de Dragon Quest X", "USB: l'unità di Dragon Quest X"),
    "Encrypted drive": ("Unidad cifrada", "ロックされたドライブ", "Unidade criptografada", "Unità cifrata"),
    "USB: an encrypted drive, maybe Dragon Quest X's (left alone)": ("USB: una unidad cifrada, quizá la de Dragon Quest X (RiftWii no la usa)", "USB: ロックされたドライブ(ドラゴンクエストXのものかも。RiftWiiは使いません)", "USB: uma unidade criptografada, talvez a de Dragon Quest X (o RiftWii não a usa)", "USB: un'unità cifrata, forse quella di Dragon Quest X (RiftWii non la usa)"),
    "The USB drive plugged in is encrypted: it may be Dragon Quest X's drive, or a Wii U's own drive. RiftWii can't read it without this Wii's WFS key (sd:/riftwii/wfskey.bin), so it leaves it alone. If it holds Dragon Quest X, keep it as it is: the game starts from the Wii's channels.": (
        "La unidad USB conectada está cifrada: puede ser la de Dragon Quest X o la propia de una Wii U. RiftWii no puede leerla sin la clave WFS de esta Wii (sd:/riftwii/wfskey.bin), así que no la usa. Si contiene Dragon Quest X, déjala como está: el juego se inicia desde los canales de la Wii.",
        "接続されているUSBドライブはロックされています。ドラゴンクエストXのドライブか、Wii U本体のドライブかもしれません。このWiiのWFSキー(sd:/riftwii/wfskey.bin)がないとRiftWiiは読めないので、使いません。ドラゴンクエストXが入っているなら、そのままにしてください。ゲームはWiiのチャンネルから起動します。",
        "A unidade USB conectada está criptografada: pode ser a de Dragon Quest X ou a própria de um Wii U. O RiftWii não consegue lê-la sem a chave WFS deste Wii (sd:/riftwii/wfskey.bin), então não a usa. Se ela tiver Dragon Quest X, deixe-a como está: o jogo inicia pelos canais do Wii.",
        "L'unità USB collegata è cifrata: può essere quella di Dragon Quest X o quella di una Wii U. RiftWii non può leggerla senza la chiave WFS di questa Wii (sd:/riftwii/wfskey.bin), quindi non la usa. Se contiene Dragon Quest X, lasciala così com'è: il gioco si avvia dai canali della Wii.",
    ),
    "Games on that drive are not listed. Check the drive on a computer; details are in sd:/riftwii/session.log.": (
        "Los juegos de esa unidad no aparecen. Revisa la unidad en un ordenador; los detalles están en sd:/riftwii/session.log.",
        "そのドライブのゲームは表示されません。パソコンでドライブを確認してください。詳しくはsd:/riftwii/session.logにあります。",
        "Os jogos dessa unidade não aparecem. Verifique a unidade em um computador; os detalhes estão em sd:/riftwii/session.log.",
        "I giochi di quell'unità non sono elencati. Controlla l'unità su un computer; i dettagli sono in sd:/riftwii/session.log."),
    "SD card problems": ("Problemas con la tarjeta SD", "SDカードの問題", "Problemas no cartão SD", "Problemi con la scheda SD"),
    "The SD card had trouble while the last game was saving. The details are in sd:/riftwii/cardlog.txt; please send that file to the RiftWii developers.": (
        "La tarjeta SD tuvo problemas mientras el último juego guardaba. Los detalles están en sd:/riftwii/cardlog.txt; envía ese archivo a los desarrolladores de RiftWii.",
        "前回のゲームのセーブ中にSDカードで問題が起きました。詳しくはsd:/riftwii/cardlog.txtにあります。このファイルをRiftWiiの開発者に送ってください。",
        "O cartão SD teve problemas enquanto o último jogo salvava. Os detalhes estão em sd:/riftwii/cardlog.txt; envie esse arquivo aos desenvolvedores da RiftWii.",
        "La scheda SD ha avuto problemi mentre l'ultimo gioco salvava. I dettagli sono in sd:/riftwii/cardlog.txt; invia quel file agli sviluppatori di RiftWii."),
    # Starting a game
    "Before you play": ("Antes de jugar", "遊ぶ前に", "Antes de jogar", "Prima di giocare"),
    "Press Start again to play.": (
        "Pulsa Jugar otra vez para empezar.",
        "もう一度「はじめる」を押すと遊べます。",
        "Aperte Jogar de novo para começar.",
        "Premi di nuovo Gioca per iniziare."),
    "Game cIOS": ("cIOS del juego", "ゲームのcIOS", "cIOS do jogo", "cIOS del gioco"),
    # The RiftWii channel
    "Add RiftWii to the Wii Menu?": (
        "¿Añadir RiftWii al Menú Wii?", "RiftWiiをWiiメニューに追加しますか?", "Adicionar a RiftWii ao Menu Wii?",
        "Aggiungere RiftWii al Menu Wii?"),
    "RiftWii can have a channel on the Wii Menu, so it starts without the Homebrew Channel. The channel only starts RiftWii from your SD card: RiftWii's updates keep working and the channel never needs reinstalling. The channel installer opens, then brings you back here. Settings can open it again later.": (
        "RiftWii puede tener un canal en el Menú Wii, para iniciarse sin el Homebrew Channel. El canal solo inicia RiftWii desde tu tarjeta SD: las actualizaciones de RiftWii siguen funcionando y el canal nunca hay que reinstalarlo. Se abre el instalador del canal y luego vuelves aquí. Ajustes puede abrirlo de nuevo más tarde.",
        "RiftWiiはWiiメニューにチャンネルを置けるので、Homebrew Channelなしで起動できます。チャンネルはSDカードのRiftWiiを起動するだけなので、RiftWiiの更新はそのまま使え、チャンネルを入れ直す必要はありません。チャンネルのインストーラーが開き、そのあとここに戻ります。あとで設定からもう一度開けます。",
        "A RiftWii pode ter um canal no Menu Wii, para iniciar sem o Homebrew Channel. O canal só inicia a RiftWii do seu cartão SD: as atualizações da RiftWii continuam funcionando e o canal nunca precisa ser reinstalado. O instalador do canal abre e depois traz você de volta aqui. As Configurações podem abri-lo de novo mais tarde.",
        "RiftWii può avere un canale nel Menu Wii, così si avvia senza l'Homebrew Channel. Il canale avvia solo RiftWii dalla tua scheda SD: gli aggiornamenti di RiftWii continuano a funzionare e il canale non va mai reinstallato. Si apre l'installer del canale, che poi ti riporta qui. Le Impostazioni possono riaprirlo più tardi."),
    "Open installer": ("Abrir instalador", "インストーラーを開く", "Abrir instalador", "Apri l'installer"),
    "No thanks": ("No, gracias", "いいえ", "Não, obrigado", "No, grazie"),
    "Installed": ("Instalado", "インストール済み", "Instalado", "Installato"),
    "Add": ("Añadir", "追加", "Adicionar", "Aggiungi"),
    "Open the channel installer?": (
        "¿Abrir el instalador del canal?", "チャンネルのインストーラーを開きますか?", "Abrir o instalador do canal?",
        "Aprire l'installer del canale?"),
    "Open": ("Abrir", "開く", "Abrir", "Apri"),
    "Cancel": ("Cancelar", "キャンセル", "Cancelar", "Annulla"),
    # Home's search: after the first matching games' names, {1} how many others.
    "and {1} more": ("y {1} más", "ほか{1}本", "e mais {1}", "e altri {1}"),
    # The game page's Online server row, for a game GameTDB lists as never online.
    "No online play": ("Sin juego en línea", "オンラインプレイなし", "Sem jogo online", "Nessun gioco online"),
    # The same row while a pack is on: the launch leaves the server to the pack.
    "Left to the pack": ("Lo decide el pack", "パックにおまかせ", "Fica com o pack", "Lo decide il pacchetto"),
    "Nothing picked in this mod": (
        "No hay nada elegido en este mod", "このMODは何も選ばれていません", "Nada escolhido neste mod",
        "Niente di scelto in questa mod"),
    # {1} the pack's name (or several, with commas).
    "{1} is switched on, but none of its options are picked, so it would change nothing. Turn it off and start the game?": (
        "{1} está activado, pero no tiene ninguna opción elegida, así que no cambiaría nada. ¿Desactivarlo e iniciar el juego?",
        "{1}はオンですが、オプションが1つも選ばれていないので何も変わりません。オフにしてゲームを始めますか?",
        "{1} está ligado, mas nenhuma opção dele foi escolhida, então não mudaria nada. Desligar e iniciar o jogo?",
        "{1} è attiva, ma nessuna delle sue opzioni è scelta, quindi non cambierebbe nulla. Disattivarla e avviare il gioco?"),
    # The screen shown while the installer starts: the line above the title.
    "The RiftWii channel": ("El canal de RiftWii", "RiftWiiチャンネル", "O canal da RiftWii", "Il canale RiftWii"),
    "Opening the installer for": ("Abriendo el instalador de", "インストーラーを開いています", "Abrindo o instalador de",
                                  "Apertura dell'installer per"),
    "RiftWii starts again when it is done.": (
        "RiftWii se inicia de nuevo al terminar.", "終わるとRiftWiiがもう一度起動します。",
        "A RiftWii inicia de novo quando terminar.", "RiftWii si riavvia quando ha finito."),
    # Why the channel installer can not be opened.
    "Copy apps/riftwii_channel from the RiftWii zip to the SD card first": (
        "Copia primero apps/riftwii_channel del zip de RiftWii a la tarjeta SD",
        "先にRiftWiiのzipにあるapps/riftwii_channelをSDカードにコピーしてください",
        "Copie primeiro apps/riftwii_channel do zip da RiftWii para o cartão SD",
        "Copia prima apps/riftwii_channel dallo zip di RiftWii sulla scheda SD"),
    "Dolphin checks real signatures, so the channel can only be installed on a Wii": (
        "Dolphin comprueba las firmas reales, así que el canal solo se puede instalar en una Wii",
        "Dolphinは本物の署名を確認するので、チャンネルはWiiにしかインストールできません",
        "O Dolphin verifica as assinaturas reais, então o canal só pode ser instalado em um Wii",
        "Dolphin controlla le firme reali, quindi il canale si può installare solo su una Wii"),
    "Installing the channel needs a d2x cIOS in slot 249, 250 or 251": (
        "Para instalar el canal hace falta un cIOS d2x en el slot 249, 250 o 251",
        "チャンネルのインストールには、スロット249、250、251のどれかにd2x cIOSが必要です",
        "Instalar o canal precisa de um cIOS d2x no slot 249, 250 ou 251",
        "Per installare il canale serve un cIOS d2x nello slot 249, 250 o 251"),
    "this start of RiftWii has no hardware access, which the installer needs. Start RiftWii from the Homebrew Channel or the RiftWii channel (version 9 or newer)": (
        "esta vez RiftWii se inició sin acceso al hardware, que el instalador necesita. Inicia RiftWii desde el Homebrew Channel o el canal de RiftWii (versión 9 o posterior)",
        "今回のRiftWiiはハードウェアアクセスなしで起動されていますが、インストーラーにはそれが必要です。Homebrew ChannelかRiftWiiチャンネル（バージョン9以降）からRiftWiiを起動してください",
        "desta vez a RiftWii foi iniciada sem acesso ao hardware, que o instalador precisa. Inicie a RiftWii pelo Homebrew Channel ou pelo canal da RiftWii (versão 9 ou mais recente)",
        "questa volta RiftWii è stato avviato senza accesso all'hardware, che serve all'installatore. Avvia RiftWii dall'Homebrew Channel o dal canale di RiftWii (versione 9 o successiva)"),
    "(Log: sd:/riftwii/session.log)": (
        "(Registro: sd:/riftwii/session.log)", "(ログ: sd:/riftwii/session.log)",
        "(Log: sd:/riftwii/session.log)", "(Log: sd:/riftwii/session.log)"),
    # No SD card at start (USB mode is not supported yet)
    "RiftWii needs an SD card": (
        "RiftWii necesita una tarjeta SD", "RiftWiiにはSDカードが必要です", "A RiftWii precisa de um cartão SD",
        "RiftWii ha bisogno di una scheda SD"),
    "USB mode is not supported yet": (
        "El modo USB aún no es compatible", "USBモードにはまだ対応していません", "O modo USB ainda não é suportado",
        "La modalità USB non è ancora supportata"),
    "No SD card was found": (
        "No se encontró ninguna tarjeta SD", "SDカードが見つかりませんでした", "Nenhum cartão SD foi encontrado",
        "Nessuna scheda SD trovata"),
    "RiftWii was started from a USB drive. It keeps its settings, logs and saves on the SD card, so for now it needs one to run. Copy the sd-card folder from the RiftWii zip to a FAT32 SD card, put the card in the Wii and start RiftWii from it.": (
        "RiftWii se inició desde una unidad USB. Guarda sus ajustes, registros y partidas en la tarjeta SD, así que por ahora necesita una para funcionar. Copia la carpeta sd-card del zip de RiftWii a una tarjeta SD en FAT32, ponla en la Wii e inicia RiftWii desde ella.",
        "RiftWiiはUSBドライブから起動されました。設定、ログ、セーブはSDカードに保存するので、今のところ動かすにはSDカードが必要です。RiftWiiのzipにあるsd-cardフォルダをFAT32のSDカードにコピーし、Wiiに入れて、そこからRiftWiiを起動してください。",
        "A RiftWii foi iniciada de uma unidade USB. Ela guarda as configurações, os registros e os saves no cartão SD, então por enquanto precisa de um para funcionar. Copie a pasta sd-card do zip da RiftWii para um cartão SD em FAT32, coloque o cartão no Wii e inicie a RiftWii por ele.",
        "RiftWii è stata avviata da un'unità USB. Tiene impostazioni, log e salvataggi sulla scheda SD, quindi per ora ne serve una per funzionare. Copia la cartella sd-card dallo zip di RiftWii su una scheda SD in FAT32, inseriscila nella Wii e avvia RiftWii da lì."),
    "RiftWii keeps its settings, logs and saves on the SD card and could not read one. Put a FAT32 SD card in the Wii with the sd-card folder from the RiftWii zip on it, then start RiftWii again.": (
        "RiftWii guarda sus ajustes, registros y partidas en la tarjeta SD y no pudo leer ninguna. Pon en la Wii una tarjeta SD en FAT32 con la carpeta sd-card del zip de RiftWii y vuelve a iniciar RiftWii.",
        "RiftWiiは設定、ログ、セーブをSDカードに保存しますが、SDカードを読み込めませんでした。RiftWiiのzipにあるsd-cardフォルダを入れたFAT32のSDカードをWiiに入れて、もう一度RiftWiiを起動してください。",
        "A RiftWii guarda as configurações, os registros e os saves no cartão SD e não conseguiu ler nenhum. Coloque no Wii um cartão SD em FAT32 com a pasta sd-card do zip da RiftWii e inicie a RiftWii de novo.",
        "RiftWii tiene impostazioni, log e salvataggi sulla scheda SD e non è riuscita a leggerne una. Inserisci nella Wii una scheda SD in FAT32 con la cartella sd-card dello zip di RiftWii, poi riavvia RiftWii."),
    "Need a card? Scan this.": (
        "¿Necesitas una? Escanea esto.", "カードが必要ならこれをスキャン", "Precisa de um? Escaneie isto.",
        "Ti serve una scheda? Scansiona qui."),
    "The SD card could not be read": (
        "No se pudo leer la tarjeta SD", "SDカードを読み込めませんでした", "Não foi possível ler o cartão SD",
        "Impossibile leggere la scheda SD"),
    "RiftWii started again and could not read the SD card this time. Press Try again. If that doesn't help, turn the Wii off, push the card in firmly and start RiftWii again.": (
        "RiftWii se volvió a iniciar y esta vez no pudo leer la tarjeta SD. Pulsa Reintentar. Si no sirve, apaga la Wii, empuja bien la tarjeta y vuelve a iniciar RiftWii.",
        "RiftWiiを再起動しましたが、今回はSDカードを読み込めませんでした。「もう一度」を押してください。だめな場合は、Wiiの電源を切り、カードをしっかり差し込んでから、もう一度RiftWiiを起動してください。",
        "A RiftWii foi reiniciada e desta vez não conseguiu ler o cartão SD. Aperte Tentar de novo. Se não resolver, desligue o Wii, empurre bem o cartão e inicie a RiftWii de novo.",
        "RiftWii si è riavviata e questa volta non è riuscita a leggere la scheda SD. Premi Riprova. Se non basta, spegni la Wii, inserisci bene la scheda e riavvia RiftWii."),
    "Try again": ("Reintentar", "もう一度", "Tentar de novo", "Riprova"),
    "The SD card was read.": (
        "Se leyó la tarjeta SD.", "SDカードを読み込みました。", "O cartão SD foi lido.", "La scheda SD è stata letta."),
    # Burned discs (a d2x cIOS reads them on older Wiis); {1} a cIOS slot.
    "Is this a burned disc?": (
        "¿Es un disco grabado?", "焼いたディスクですか?", "É um disco gravado?", "È un disco masterizzato?"),
    "The drive could not read this disc. If it is a burned disc, RiftWii can read it through d2x on older Wiis (later Wii drives read only Nintendo discs). Burned discs can wear out the disc drive sooner: use them at your own risk. The menu then restarts under IOS{1} for this session.": (
        "La unidad no pudo leer este disco. Si es un disco grabado, RiftWii puede leerlo con d2x en las Wii más antiguas (las unidades posteriores solo leen discos de Nintendo). Los discos grabados pueden desgastar antes la unidad: úsalos bajo tu propia responsabilidad. El menú se reinicia entonces con el IOS{1} para esta sesión.",
        "ドライブがこのディスクを読めませんでした。焼いたディスクなら、古いWiiではRiftWiiがd2x経由で読めます (後期のWiiのドライブは任天堂のディスクしか読めません)。焼いたディスクはディスクドライブの寿命を縮めることがあります。自己責任で使ってください。その場合、このセッションの間メニューをIOS{1}で再起動します。",
        "A unidade não conseguiu ler este disco. Se for um disco gravado, a RiftWii pode lê-lo pelo d2x nos Wii mais antigos (as unidades posteriores só leem discos da Nintendo). Discos gravados podem desgastar a unidade mais cedo: use-os por sua conta e risco. O menu então reinicia no IOS{1} nesta sessão.",
        "L'unità non è riuscita a leggere questo disco. Se è un disco masterizzato, RiftWii può leggerlo tramite d2x sulle Wii più vecchie (le unità successive leggono solo dischi Nintendo). I dischi masterizzati possono consumare prima l'unità: usali a tuo rischio. Il menu si riavvia quindi con l'IOS{1} per questa sessione."),
    "Burned disc: it wears the Wii's disc drive more than a pressed disc does. Play at your own risk.": (
        "Disco grabado: desgasta la unidad de la Wii más que un disco original. Juega bajo tu propia responsabilidad.",
        "焼いたディスクです。正規のディスクよりWiiのドライブに負担がかかります。自己責任で遊んでください。",
        "Disco gravado: ele desgasta a unidade do Wii mais que um disco original. Jogue por sua conta e risco.",
        "Disco masterizzato: consuma l'unità della Wii più di un disco originale. Gioca a tuo rischio."),
    "Try with d2x": ("Probar con d2x", "d2xで試す", "Tentar com d2x", "Prova con d2x"),
    "The menu runs under IOS{1} for this session, to read burned discs. Pick the disc.": (
        "El menú usa el IOS{1} en esta sesión para leer discos grabados. Elige el disco.",
        "焼いたディスクを読むため、このセッションではメニューがIOS{1}で動いています。ディスクを選んでください。",
        "O menu usa o IOS{1} nesta sessão para ler discos gravados. Escolha o disco.",
        "In questa sessione il menu usa l'IOS{1} per leggere i dischi masterizzati. Scegli il disco."),
    "The drive cannot read this disc, even through d2x. Later Wii drives read only Nintendo discs, never burned ones; on an older Wii, the burn may be bad.": (
        "La unidad no puede leer este disco, ni siquiera con d2x. Las unidades posteriores de Wii solo leen discos de Nintendo, nunca grabados; en una Wii antigua, puede que la grabación esté mal.",
        "d2xを使ってもドライブがこのディスクを読めません。後期のWiiのドライブは任天堂のディスクしか読めず、焼いたディスクは読めません。古いWiiなら、書き込みが失敗しているかもしれません。",
        "A unidade não consegue ler este disco, nem pelo d2x. As unidades posteriores do Wii só leem discos da Nintendo, nunca gravados; num Wii antigo, a gravação pode estar ruim.",
        "L'unità non riesce a leggere questo disco, nemmeno tramite d2x. Le unità Wii successive leggono solo dischi Nintendo, mai masterizzati; su una Wii più vecchia, la masterizzazione potrebbe essere difettosa."),
    "The drive cannot read this disc. If it is a burned disc, RiftWii needs a d2x cIOS to read it.": (
        "La unidad no puede leer este disco. Si es un disco grabado, RiftWii necesita un cIOS d2x para leerlo.",
        "ドライブがこのディスクを読めません。焼いたディスクを読むには、RiftWiiにd2x cIOSが必要です。",
        "A unidade não consegue ler este disco. Se for um disco gravado, a RiftWii precisa de um cIOS d2x para lê-lo.",
        "L'unità non riesce a leggere questo disco. Se è un disco masterizzato, RiftWii ha bisogno di un cIOS d2x per leggerlo."),
    "RiftWii could not restart. Start it again from the Homebrew Channel.": (
        "RiftWii no pudo reiniciarse. Vuelve a iniciarla desde el Homebrew Channel.",
        "RiftWiiを再起動できませんでした。Homebrew Channelからもう一度起動してください。",
        "A RiftWii não conseguiu reiniciar. Inicie-a de novo pelo Homebrew Channel.",
        "RiftWii non è riuscita a riavviarsi. Avviala di nuovo dall'Homebrew Channel."),
    "1 game": (
        "1 juego",
        "ゲーム1本",
        "1 jogo",
        "1 gioco"),
    "{1} games": (
        "{1} juegos",
        "ゲーム{1}本",
        "{1} jogos",
        "{1} giochi"),
    # Search ({1}: the words typed).
    "Search \"{1}\"": ("Búsqueda \"{1}\"", "検索「{1}」", "Busca \"{1}\"", "Ricerca \"{1}\""),
    "No game matches \"{1}\". Press 1 for all games.": (
        "Ningún juego coincide con \"{1}\". Pulsa 1 para ver todos.",
        "「{1}」に一致するゲームはありません。1ですべてのゲームを表示します。",
        "Nenhum jogo corresponde a \"{1}\". Aperte 1 para ver todos.",
        "Nessun gioco corrisponde a \"{1}\". Premi 1 per vederli tutti."),
    "1: all games": ("1: todos los juegos", "1: すべてのゲーム", "1: todos os jogos", "1: tutti i giochi"),
    "Search games": ("Buscar juegos", "ゲームを検索", "Buscar jogos", "Cerca giochi"),
    "Search": ("Buscar", "検索", "Buscar", "Cerca"),
    "Space": ("Espacio", "スペース", "Espaço", "Spazio"),
    "Clear": ("Borrar", "全消去", "Limpar", "Cancella"),
    # The key that deletes the last letter: keep it short (a 48-wide key).
    "Del": ("Bor", "削除", "Apg", "Canc"),
    "Homebrew Channel": (
        "Homebrew Channel",
        "Homebrew Channel",
        "Homebrew Channel",
        "Homebrew Channel"),
    "Wii Menu": (
        "Menú de Wii",
        "Wiiメニュー",
        "Menu Wii",
        "Menu Wii"),
    "Power off": (
        "Apagar",
        "電源を切る",
        "Desligar",
        "Spegni"),
    "HOME Menu": (
        "Menú HOME",
        "HOMEメニュー",
        "Menu HOME",
        "Menu HOME"),
    "Close": (
        "Cerrar",
        "とじる",
        "Fechar",
        "Chiudi"),
    # Problem reports
    "Sending a report": ("Enviando un informe", "レポートを送信中", "Enviando um relatório", "Invio della segnalazione"),
    "Gathering the logs and sending them. This can take half a minute...": (
        "Reuniendo los registros y enviándolos. Puede tardar medio minuto...",
        "ログを集めて送信しています。30秒ほどかかることがあります...",
        "Juntando os registros e enviando. Pode levar meio minuto...",
        "Raccolta dei log e invio. Può richiedere mezzo minuto..."),
    "Report not sent": ("Informe no enviado", "レポートを送信できませんでした", "Relatório não enviado", "Segnalazione non inviata"),
    "It could not be sent: {1}. It is saved on the SD card as sd:/riftwii/report.txt: send that file instead.": (
        "No se pudo enviar: {1}. Está guardado en la tarjeta SD como sd:/riftwii/report.txt: envía ese archivo.",
        "送信できませんでした: {1}。SDカードに sd:/riftwii/report.txt として保存したので、代わりにそのファイルを送ってください。",
        "Não foi possível enviar: {1}. Ele está salvo no cartão SD como sd:/riftwii/report.txt: envie esse arquivo.",
        "Impossibile inviarla: {1}. È salvata sulla scheda SD come sd:/riftwii/report.txt: invia quel file."),
    "It could not be sent or saved: {1}": (
        "No se pudo enviar ni guardar: {1}",
        "送信も保存もできませんでした: {1}",
        "Não foi possível enviar nem salvar: {1}",
        "Impossibile inviarla o salvarla: {1}"),
    "Send this link to whoever is helping you, or scan the code with a phone:": (
        "Envía este enlace a quien te esté ayudando, o escanea el código con un móvil:",
        "手伝ってくれている人にこのリンクを送るか、スマートフォンでコードを読み取ってください:",
        "Envie este link para quem está ajudando você, ou leia o código com um celular:",
        "Invia questo link a chi ti sta aiutando, oppure inquadra il codice con un telefono:"),
    "The report was too big, so parts of it were left out.": (
        "El informe era demasiado grande, así que se omitieron algunas partes.",
        "レポートが大きすぎたため、一部を省きました。",
        "O relatório era grande demais, então algumas partes ficaram de fora.",
        "La segnalazione era troppo grande, quindi alcune parti sono state omesse."),
    "Report sent": ("Informe enviado", "レポートを送信しました", "Relatório enviado", "Segnalazione inviata"),
    "It holds RiftWii's logs and settings, the game's choices and packs, and which console, IOS and controllers this is. It goes to dpaste.com, or paste.rs when dpaste.com can't be reached, where anyone with its link can read it.": (
        "Incluye los registros y ajustes de RiftWii, las opciones y packs del juego, y qué consola, IOS y mandos son. Se envía a dpaste.com, o a paste.rs si no se puede llegar a dpaste.com, donde cualquiera con el enlace puede leerlo.",
        "RiftWiiのログと設定、ゲームの選択とパック、本体・IOS・コントローラーの情報が入っています。dpaste.comに送られ（dpaste.comにつながらないときはpaste.rs）、リンクを知っている人なら誰でも読めます。",
        "Ele traz os registros e as configurações do RiftWii, as escolhas e os packs do jogo, e qual console, IOS e controles são. Vai para o dpaste.com, ou para o paste.rs se o dpaste.com não puder ser alcançado, onde qualquer pessoa com o link pode lê-lo.",
        "Contiene i log e le impostazioni di RiftWii, le scelte e i pack del gioco, e quali console, IOS e controller sono. Va su dpaste.com, o su paste.rs se dpaste.com non è raggiungibile, dove chiunque abbia il link può leggerla."),
    "RiftWii crashed last time": ("RiftWii se bloqueó la última vez", "前回RiftWiiがクラッシュしました", "O RiftWii travou da última vez", "L'ultima volta RiftWii si è bloccato"),
    "The game crashed last time": ("El juego se bloqueó la última vez", "前回ゲームがクラッシュしました", "O jogo travou da última vez", "L'ultima volta il gioco si è bloccato"),
    "The last launch failed": ("El último inicio falló", "前回の起動に失敗しました", "A última inicialização falhou", "L'ultimo avvio non è riuscito"),
    "RiftWii ran out of memory last time": ("La última vez RiftWii se quedó sin memoria", "前回RiftWiiのメモリが足りなくなりました", "Da última vez o RiftWii ficou sem memória", "L'ultima volta RiftWii ha esaurito la memoria"),
    "RiftWii ran out of memory and restarted.": ("RiftWii se quedó sin memoria y se reinició.", "RiftWiiのメモリが足りなくなったため、再起動しました。", "O RiftWii ficou sem memória e reiniciou.", "RiftWii ha esaurito la memoria e si è riavviato."),
    "Send a report of what happened?": (
        "¿Enviar un informe de lo que pasó?",
        "何が起きたかのレポートを送信しますか？",
        "Enviar um relatório do que aconteceu?",
        "Inviare una segnalazione di quello che è successo?"),
    "Send": ("Enviar", "送信", "Enviar", "Invia"),
    "Send a problem report": ("Enviar un informe de problema", "問題のレポートを送信", "Enviar um relatório de problema", "Invia una segnalazione di problema"),
    "Send a problem report?": ("¿Enviar un informe de problema?", "問題のレポートを送信しますか？", "Enviar um relatório de problema?", "Inviare una segnalazione di problema?"),
    # GameCube adapter On, on a Wii U
    "Left as it was.": (
        "Se dejó como estaba.",
        "変更しませんでした。",
        "Deixado como estava.",
        "Lasciato com'era."),
    # Themes (wii/menu/menutheme.cpp, docs/THEMES.md)
    "Theme": ("Tema", "テーマ", "Tema", "Tema"),
    "Default": ("Predeterminado", "標準", "Padrão", "Predefinito"),
    "No themes in sd:/riftwii/themes. The zip's themes folder has one to copy there.": (
        "No hay temas en sd:/riftwii/themes. La carpeta themes del zip tiene uno para copiar allí.",
        "sd:/riftwii/themesにテーマがありません。zipのthemesフォルダーにコピーできるテーマがあります。",
        "Não há temas em sd:/riftwii/themes. A pasta themes do zip tem um para copiar para lá.",
        "Nessun tema in sd:/riftwii/themes. La cartella themes dello zip ne ha uno da copiare lì."),
    "Restart the menu?": ("¿Reiniciar el menú?", "メニューを再起動しますか？", "Reiniciar o menu?", "Riavviare il menu?"),
    "Restart": ("Reiniciar", "再起動", "Reiniciar", "Riavvia"),
    "Theme: {1}": ("Tema: {1}", "テーマ: {1}", "Tema: {1}", "Tema: {1}"),
    "Clock": ("Reloj", "時計", "Relógio", "Orologio"),
    "12-hour": ("12 horas", "12時間", "12 horas", "12 ore"),
    "24-hour": ("24 horas", "24時間", "24 horas", "24 ore"),
    "Menu font": ("Fuente del menú", "メニューのフォント", "Fonte do menu", "Carattere del menu"),
    # The Mods page's picture popup, above the file name, for a mod without a picture.
    "Add a picture:": ("Añade una imagen:", "画像を追加:", "Adicione uma imagem:", "Aggiungi un'immagine:"),
    "RiftWii stopped while reading the Wii Menu's font last time, so it uses its own. Send a problem report so this can be fixed.": (
        "RiftWii se detuvo al leer la fuente del Menú de Wii la última vez, así que usa la suya. Envía un informe de problemas para que se pueda arreglar.",
        "前回、Wiiメニューのフォントを読み込んでいる間にRiftWiiが止まったため、RiftWiiのフォントを使います。直せるように、問題レポートを送ってください。",
        "O RiftWii parou ao ler a fonte do Menu Wii da última vez, então usa a própria. Envie um relatório de problema para que isso seja corrigido.",
        "L'ultima volta RiftWii si è fermato leggendo il font del Menu Wii, quindi usa il suo. Invia una segnalazione così si può correggere."),
    "The Wii Menu's font could not be read, so RiftWii's is used.": (
        "No se pudo leer la fuente del Menú de Wii, así que se usa la de RiftWii.",
        "Wiiメニューのフォントを読み込めなかったため、RiftWiiのフォントを使います。",
        "Não foi possível ler a fonte do Menu do Wii, então a do RiftWii é usada.",
        "Non è stato possibile leggere il carattere del Menu Wii, quindi si usa quello di RiftWii."),
    "Files from a Mac on the SD card": ("Archivos de un Mac en la tarjeta SD", "SDカードにMacのファイルがあります",
        "Arquivos de um Mac no cartão SD", "File di un Mac sulla scheda SD"),
    'This SD card has hidden files that macOS makes when it copies (names that start with "._"). RiftWii skips them, but they fill the card and can confuse other homebrew. To remove them, put the card in your Mac, open Terminal and type: dot_clean -m /Volumes/ followed by the card\'s name. On Windows, delete the files whose names start with "._".': (
        "Esta tarjeta SD tiene archivos ocultos que macOS crea al copiar (nombres que empiezan por \"._\"). "
        "RiftWii los ignora, pero ocupan espacio y pueden confundir a otros homebrew. Para quitarlos, pon la tarjeta "
        "en tu Mac, abre Terminal y escribe: dot_clean -m /Volumes/ seguido del nombre de la tarjeta. En Windows, "
        "borra los archivos cuyo nombre empieza por \"._\".",
        "このSDカードには、macOSがコピー時に作る隠しファイル（名前が「._」で始まるもの）があります。"
        "RiftWiiは無視しますが、容量を使い、他のHomebrewを混乱させることがあります。削除するには、カードをMacに入れ、"
        "ターミナルで dot_clean -m /Volumes/ に続けてカードの名前を入力してください。Windowsでは、名前が「._」で始まるファイルを削除してください。",
        "Este cartão SD tem arquivos ocultos que o macOS cria ao copiar (nomes que começam com \"._\"). "
        "O RiftWii os ignora, mas eles ocupam espaço e podem confundir outros homebrews. Para removê-los, coloque o cartão "
        "no seu Mac, abra o Terminal e digite: dot_clean -m /Volumes/ seguido do nome do cartão. No Windows, "
        "apague os arquivos cujos nomes começam com \"._\".",
        "Questa scheda SD ha file nascosti che macOS crea quando copia (nomi che iniziano con \"._\"). "
        "RiftWii li ignora, ma occupano spazio e possono confondere altri homebrew. Per rimuoverli, inserisci la scheda "
        "nel tuo Mac, apri il Terminale e scrivi: dot_clean -m /Volumes/ seguito dal nome della scheda. Su Windows, "
        "elimina i file il cui nome inizia con \"._\"."),
    "RiftWii doesn't play CISO files. Convert it to ISO or RVZ with Dolphin (right-click the game, Convert File).": (
        "RiftWii no juega archivos CISO. Conviértelo a ISO o RVZ con Dolphin (clic derecho en el juego, Convertir archivo).",
        "RiftWiiはCISOファイルを遊べません。DolphinでISOかRVZに変換してください（ゲームを右クリックして「ファイルを変換」）。",
        "O RiftWii não roda arquivos CISO. Converta para ISO ou RVZ com o Dolphin (clique com o botão direito no jogo, Converter arquivo).",
        "RiftWii non avvia i file CISO. Convertilo in ISO o RVZ con Dolphin (clic destro sul gioco, Converti file)."),
    "This code mod can't start": ("Este mod de códigos no puede iniciarse", "このコードModは起動できません",
        "Este mod de códigos não pode iniciar", "Questo mod di codici non può partire"),
    "Start with RiftWii's extras?": (
        "¿Iniciar con los extras de RiftWii?",
        "RiftWiiの追加機能ありで起動しますか？",
        "Iniciar com os extras do RiftWii?",
        "Avviare con gli extra di RiftWii?"),
    "Most code mods run with RiftWii's extras. If one stays on a black screen, start it without. Set Extras on the Mods page to stop this question.": (
        "La mayoría de los mods de códigos funcionan con los extras de RiftWii. Si uno se queda en negro, inícialo sin ellos. Elige Extras en la página Mods para no ver esta pregunta.",
        "多くのコードModはRiftWiiの追加機能ありで動きます。画面が黒いままなら、追加機能なしで起動してください。MODのページで追加機能を選ぶと、この質問は出なくなります。",
        "A maioria dos mods de códigos funciona com os extras do RiftWii. Se a tela ficar preta, inicie sem. Defina Extras na página Mods para não ver esta pergunta.",
        "La maggior parte dei mod di codici funziona con gli extra di RiftWii. Se resta nero, avvialo senza. Imposta Extra nella pagina Mod per non vedere questa domanda."),
    "Back to RiftWii, game settings": (
        "Volver, ajustes del juego",
        "RiftWiiに戻る、ゲーム設定",
        "Voltar, opções do jogo",
        "Ritorno, opzioni del gioco"),
    "Extras": (
        "Extras",
        "追加機能",
        "Extras",
        "Extra"),
    "Crash logs": (
        "Registro de fallos",
        "クラッシュ記録",
        "Registro de falhas",
        "Log dei crash"),
    "On: the way back to RiftWii, Reset, this page's game settings, the 480p fix and online play. Off: as the mod's own loader. Ask every launch: this question at every launch.": (
        "Sí: volver a RiftWii, Reset, los ajustes del juego de esta página, el arreglo de 480p y el juego en línea. No: como su propio cargador. Preguntar siempre: esta pregunta en cada inicio.",
        "オン: RiftWiiに戻る、リセット、このページのゲーム設定、480pの修正、オンライン。オフ: Mod自身のローダーと同じ。起動のたびにたずねる: 起動ごとにこの質問をします。",
        "Sim: voltar ao RiftWii, Reset, as opções do jogo desta página, a correção de 480p e o jogo online. Não: como o próprio carregador. Perguntar sempre: esta pergunta a cada início.",
        "Sì: ritorno a RiftWii, Reset, le opzioni del gioco di questa pagina, la correzione 480p e il gioco online. No: come il suo loader. Chiedi ogni volta: questa domanda a ogni avvio."),
    "Off: no crash report. On: saves a crash report to the SD card if {1} crashes, using about 4 KB of the game's memory (some mods freeze with it on).": (
        "No: sin informe de fallos. Sí: guarda un informe en la tarjeta SD si {1} falla, con unos 4 KB de la memoria del juego (algunos mods se congelan con él).",
        "オフ: クラッシュ記録なし。オン: {1}がクラッシュしたらSDカードに記録を保存します。ゲームのメモリーを約4KB使います（オンだと止まるModもあります）。",
        "Não: sem relatório de falhas. Sim: salva um relatório no cartão SD se {1} travar, usando cerca de 4 KB da memória do jogo (alguns mods travam com ele ligado).",
        "No: nessun rapporto di crash. Sì: salva un rapporto sulla scheda SD se {1} va in crash, usando circa 4 KB della memoria del gioco (alcuni mod si bloccano con esso attivo)."),
    "Could not write sd:/riftwii/codemods.txt: the answer lasts until RiftWii closes.": (
        "No se pudo escribir sd:/riftwii/codemods.txt: la respuesta durará hasta que cierres RiftWii.",
        "sd:/riftwii/codemods.txt に書き込めませんでした。この選択はRiftWiiを閉じるまで使われます。",
        "Não foi possível gravar sd:/riftwii/codemods.txt: a resposta vale até o RiftWii ser fechado.",
        "Impossibile scrivere sd:/riftwii/codemods.txt: la risposta vale finché RiftWii non si chiude."),
    "This answer was not kept: sd:/riftwii/codemods.txt can't take it now.": (
        "Esta respuesta no se guardó: sd:/riftwii/codemods.txt no puede aceptarla ahora.",
        "この選択は保存されませんでした。今は sd:/riftwii/codemods.txt に入れられません。",
        "Esta resposta não foi guardada: sd:/riftwii/codemods.txt não pode aceitá-la agora.",
        "Questa risposta non è stata salvata: sd:/riftwii/codemods.txt ora non può accettarla."),
    "Ask every launch": (
        "Preguntar siempre",
        "起動のたびにたずねる",
        "Perguntar sempre",
        "Chiedi ogni volta"),
    "With extras": (
        "Con extras",
        "追加機能あり",
        "Com extras",
        "Con gli extra"),
    "Without extras": (
        "Sin extras",
        "追加機能なし",
        "Sem extras",
        "Senza extra"),
    "As the mod's own loader": (
        "Como el cargador del propio mod",
        "Mod自身のローダーと同じ",
        "Como o carregador do próprio mod",
        "Come il loader del mod stesso"),
    "{1} has more codes than the game has room for ({2}, room for {3}). It needs the file gameconfig.txt (or gc.txt) from the same download as the mod. Copy it into the mod's own folder on the SD card, {4}, so it can't replace another mod's. Not in the download? Ask whoever made the mod.": (
        '{1} tiene más códigos de los que caben en el juego ({2}, hay sitio para {3}). Necesita el archivo gameconfig.txt (o gc.txt) de la misma descarga que el mod. Cópialo en la carpeta del propio mod en la tarjeta SD, {4}, así no reemplaza el de otro mod. ¿No está en la descarga? Pregunta a quien hizo el mod.',
        '{1}のコードはゲームに入る量を超えています（{2}、空きは{3}）。Modと同じダウンロードに入っているgameconfig.txt（またはgc.txt）が必要です。ほかのModのものを上書きしないよう、SDカードのそのMod自身のフォルダ（{4}）にコピーしてください。ダウンロードにない場合は、Modの作者に聞いてください。',
        '{1} tem mais códigos do que cabem no jogo ({2}, espaço para {3}). Ele precisa do arquivo gameconfig.txt (ou gc.txt) do mesmo download do mod. Copie-o para a pasta do próprio mod no cartão SD, {4}, assim ele não substitui o de outro mod. Não está no download? Pergunte a quem fez o mod.',
        '{1} ha più codici di quanti ne entrino nel gioco ({2}, spazio per {3}). Serve il file gameconfig.txt (o gc.txt) dallo stesso download del mod. Copialo nella cartella del mod stesso sulla scheda SD, {4}, così non sostituisce quello di un altro mod. Non è nel download? Chiedi a chi ha fatto il mod.'),
    "The codes take {1}, but {2} only makes room for {3}. Turn off some cheats on this game's Cheats page, or turn off a code mod.": (
        "Los códigos ocupan {1}, pero {2} solo deja sitio para {3}. Desactiva algunos trucos en la página de Trucos de "
        "este juego, o desactiva un mod de códigos.",
        "コードは{1}ありますが、{2}が用意する場所は{3}だけです。このゲームのチートのページでチートをいくつかオフにするか、"
        "コードModをオフにしてください。",
        "Os códigos ocupam {1}, mas {2} só reserva espaço para {3}. Desligue algumas trapaças na página de Trapaças deste "
        "jogo, ou desligue um mod de códigos.",
        "I codici occupano {1}, ma {2} lascia spazio solo per {3}. Disattiva alcuni trucchi nella pagina Trucchi di "
        "questo gioco, o disattiva un mod di codici."),
    "Aspect ratio": ("Relación de aspecto", "アスペクト比", "Proporção da tela", "Proporzioni"),
    "Wii Remote speaker": ("Altavoz del mando de Wii", "Wiiリモコンのスピーカー", "Alto-falante do Wii Remote",
        "Altoparlante del telecomando Wii"),
    "Region strings fix": ("Corrección de textos de región", "地域文字列の修正", "Correção de textos de região",
        "Correzione testi della regione"),
    "Controllers act as": (
        "Los mandos actúan como",
        "コントローラーの役割",
        "Os controles agem como",
        "I controller fanno da"),
    "Classic": ("Clásico", "クラシック", "Clássico", "Tradizionale"),
    "Controls from a pack: 'Controllers act as' is off.": (
        "Paquete con controles: sin 'Los mandos actúan como'.",
        "パックが独自の操作を使うため、「コントローラーの役割」はオフです。",
        "Controles do pacote: sem 'Os controles agem como'.",
        "Pacchetto con comandi: senza 'I controller fanno da'."),
    "Pack not checked: 'Controllers act as' is off.": (
        "Paquete no comprobado: sin 'Los mandos actúan como'.",
        "パックを確認できないため、「コントローラーの役割」はオフです。",
        "Pacote não verificado: sem 'Os controles agem como'.",
        "Pacchetto non letto: senza 'I controller fanno da'."),
    "Sideways": ("De lado", "横持ち", "De lado", "Di lato"),
    "Pointing": ("Apuntando", "ポインター", "Apontando", "Puntamento"),
    "Each GameCube controller plays as a Classic Controller (port 1 as Wii Remote 1 and so on), for games that take one.": (
        "Cada mando de GameCube juega como un mando clásico (el puerto 1 como el mando de Wii 1, y así sucesivamente), en los juegos que lo admiten.",
        "各ゲームキューブコントローラーがクラシックコントローラーとして動きます（ポート1はWiiリモコン1、以下同様）。対応するゲーム用です。",
        "Cada controle de GameCube joga como um Classic Controller (a porta 1 como o Wii Remote 1 e assim por diante), nos jogos que aceitam um.",
        "Ogni controller GameCube gioca come un controller tradizionale (la porta 1 come il telecomando Wii 1 e così via), nei giochi che lo supportano."),
    "Default: an enabled pack asks for {1}, so the GameCube controllers play that way. Pick another choice to change it.": (
        "Predeterminado: un paquete activado pide {1}, así que los mandos de GameCube juegan así. Elige otra opción para cambiarlo.",
        "標準: 有効なパックが{1}を求めているので、ゲームキューブコントローラーはそのように動きます。変えるにはほかの選択肢を選んでください。",
        "Padrão: um pacote ativado pede {1}, então os controles de GameCube jogam assim. Escolha outra opção para mudar isso.",
        "Predefinito: un pacchetto attivo chiede {1}, quindi i controller GameCube giocano così. Scegli un'altra opzione per cambiarlo."),
    "In a game where RiftWii can't read Classic Controllers, the game gets them as Classic Controllers.": (
        "En un juego donde RiftWii no puede leer los Mandos Clásicos, el juego los recibe como Mandos Clásicos.",
        "RiftWiiがクラシックコントローラを読み取れないゲームでは、ゲームはそれをクラシックコントローラとして受け取ります。",
        "Em um jogo em que o RiftWii não consegue ler Classic Controllers, o jogo os recebe como Classic Controllers.",
        "In un gioco in cui RiftWii non può leggere i Controller tradizionali, il gioco li riceve come Controller tradizionali."),
    "A code build doesn't use it.": ("Una compilación de código no lo usa.", "コードビルドでは使われません。", "Uma build de código não o usa.",
        "Una build di codice non lo usa."),
    "Not in this game: it clears the memory RiftWii needs for this.": (
        "No en este juego: borra la memoria que RiftWii necesita para esto.",
        "このゲームでは使えません。RiftWiiがこれに使うメモリをゲームが消してしまいます。",
        "Não neste jogo: ele apaga a memória de que o RiftWii precisa para isto.",
        "Non in questo gioco: cancella la memoria che serve a RiftWii per questo."),
    "Default: GameCube controllers work only in games made for them. Pick a Wii controller for them to play as one in this game.": (
        "Predeterminado: los mandos de GameCube solo funcionan en los juegos hechos para ellos. Elige un mando de Wii para que jueguen como uno en este juego.",
        "標準: ゲームキューブコントローラーは対応するゲームでのみ使えます。Wiiのコントローラーを選ぶと、このゲームではそのコントローラーとして遊べます。",
        "Padrão: os controles de GameCube só funcionam nos jogos feitos para eles. Escolha um controle de Wii para que joguem como um neste jogo.",
        "Predefinito: i controller GameCube funzionano solo nei giochi pensati per loro. Scegli un controller Wii per farli giocare come tale in questo gioco."),
    "Each Classic Controller plays as a GameCube controller in the first free port, for games that take GameCube controllers but not a Classic Controller. ZR and ZL are Z, + and - are Start. Its HOME opens the HOME Menu, and the game doesn't see the Wii Remote it's plugged into. In a game where RiftWii can't open the HOME Menu, the game sees that Wii Remote with nothing plugged in, and the Classic Controller's HOME is its HOME. If all four ports are taken, the game gets it as a Classic Controller instead.": (
        "Cada Mando Clásico juega como un mando de GameCube en el primer puerto libre, para juegos que aceptan mandos de GameCube pero no el Mando Clásico. ZR y ZL son Z, + y - son Start. Su HOME abre el menú HOME, y el juego no ve el mando de Wii al que está conectado. En un juego donde RiftWii no puede abrir el menú HOME, el juego ve ese mando de Wii sin nada conectado, y el HOME del Mando Clásico es su HOME. Si los cuatro puertos están ocupados, el juego lo recibe como Mando Clásico.",
        "各クラシックコントローラが、空いている最初のポートのゲームキューブコントローラーとして動きます。ゲームキューブコントローラーに対応していてクラシックコントローラに対応していないゲーム用です。ZRとZLがZ、+と-がスタートです。クラシックコントローラのHOMEでHOMEメニューが開き、つないでいるWiiリモコンはゲームからは見えません。RiftWiiがHOMEメニューを開けないゲームでは、そのWiiリモコンは何もつないでいないWiiリモコンとしてゲームに見え、クラシックコントローラのHOMEがそのWiiリモコンのHOMEになります。4つのポートがすべて使われているときは、ゲームにはクラシックコントローラとして見えます。",
        "Cada Classic Controller joga como um controle de GameCube na primeira porta livre, para jogos que aceitam controles de GameCube mas não o Classic Controller. ZR e ZL são o Z, + e - são o Start. O HOME dele abre o menu HOME, e o jogo não vê o Wii Remote em que ele está conectado. Num jogo em que o RiftWii não consegue abrir o menu HOME, o jogo vê esse Wii Remote sem nada conectado, e o HOME do Classic Controller é o HOME dele. Se as quatro portas estiverem ocupadas, o jogo o recebe como Classic Controller.",
        "Ogni Controller tradizionale gioca come un controller GameCube nella prima porta libera, per i giochi che accettano i controller GameCube ma non il Controller tradizionale. ZR e ZL sono Z, + e - sono Start. Il suo HOME apre il menu HOME, e il gioco non vede il telecomando Wii a cui è collegato. In un gioco in cui RiftWii non può aprire il menu HOME, il gioco vede quel telecomando Wii senza nulla collegato, e l'HOME del Controller tradizionale è il suo HOME. Se tutte e quattro le porte sono occupate, il gioco lo riceve come Controller tradizionale."),
    "In games where RiftWii can read it, a Classic Controller plays the same way (its right stick as the C-stick, - as -, HOME as HOME), with its own Wii Remote's number if no GameCube controller or other Classic Controller uses it, otherwise the first number free, waiting while none is.": (
        "En los juegos donde RiftWii puede leerlo, un Mando Clásico juega igual (su palanca derecha como la palanca C, - como -, HOME como HOME), con el número de su propio mando de Wii si ningún mando de GameCube ni otro Mando Clásico lo usa; si no, con el primer número libre, y espera mientras no haya ninguno.",
        "RiftWiiが読み取れるゲームでは、クラシックコントローラも同じように動きます（右スティックがCスティック、-が-、HOMEがHOME）。つないでいるWiiリモコンの番号をゲームキューブコントローラーもほかのクラシックコントローラも使っていなければその番号、使っていれば空いている最初の番号になります（空きがなければ、空くまで待ちます）。",
        "Nos jogos em que o RiftWii consegue lê-lo, um Classic Controller joga do mesmo jeito (o analógico direito como o C-stick, - como -, HOME como HOME), com o número do próprio Wii Remote se nenhum controle de GameCube nem outro Classic Controller o usa; senão, com o primeiro número livre, e espera enquanto não houver nenhum.",
        "Nei giochi in cui RiftWii può leggerlo, un Controller tradizionale gioca allo stesso modo (la levetta destra come la levetta C, - come -, HOME come HOME), con il numero del proprio telecomando Wii se nessun controller GameCube né altro Controller tradizionale lo usa, altrimenti con il primo numero libero, e aspetta finché non ce n'è uno."),
    "Wii Remote + Nunchuk": ("Mando de Wii + Nunchuk", "Wiiリモコン＋ヌンチャク", "Wii Remote + Nunchuk",
        "Telecomando Wii + Nunchuk"),
    "Each GameCube controller plays as a Wii Remote with a Nunchuk (port 1 as Wii Remote 1 and so on): X shakes it, the C-stick moves the pointer.": (
        "Cada mando de GameCube juega como un mando de Wii con Nunchuk (el puerto 1 como el mando de Wii 1, y así sucesivamente): X lo agita, la palanca C mueve el puntero.",
        "各ゲームキューブコントローラーがヌンチャク付きのWiiリモコンとして動きます（ポート1はWiiリモコン1、以下同様）。Xで振る、Cスティックでポインターを動かします。",
        "Cada controle de GameCube joga como um Wii Remote com Nunchuk (a porta 1 como o Wii Remote 1 e assim por diante): X o sacode, o C-stick move o ponteiro.",
        "Ogni controller GameCube gioca come un telecomando Wii con Nunchuk (la porta 1 come il telecomando Wii 1 e così via): X lo scuote, la levetta C muove il puntatore."),
    "Sideways Wii Remote": ("Mando de Wii de lado", "横持ちWiiリモコン", "Wii Remote na horizontal",
        "Telecomando Wii in orizzontale"),
    "Each GameCube controller plays as a Wii Remote held sideways (port 1 as Wii Remote 1 and so on): A is 2, B is 1, the control stick is its D-pad, the C-stick tilts it or aims, a tap of L toggles the pointer, R shakes it.": (
        "Cada mando de GameCube juega como un mando de Wii en horizontal (el puerto 1 como el mando de Wii 1, y así sucesivamente): A es 2, B es 1, la palanca de control es su cruceta, la palanca C lo inclina o apunta, un toque de L muestra u oculta el puntero, R lo agita.",
        "各ゲームキューブコントローラーが横に持ったWiiリモコンとして動きます（ポート1はWiiリモコン1、以下同様）。Aが2、Bが1、コントロールスティックが十字ボタン、Cスティックで傾けるかポインターを動かし、Lを押すたびにポインターを出したり消したりし、Rで振ります。",
        "Cada controle de GameCube joga como um Wii Remote segurado na horizontal (a porta 1 como o Wii Remote 1 e assim por diante): A é o 2, B é o 1, o control stick é o seu direcional, o C-stick o inclina ou mira, um toque em L mostra ou esconde o ponteiro, R o sacode.",
        "Ogni controller GameCube gioca come un telecomando Wii tenuto in orizzontale (la porta 1 come il telecomando Wii 1 e così via): A è il 2, B è l'1, la levetta di controllo è la sua croce direzionale, la levetta C lo inclina o mira, un tocco di L mostra o nasconde il puntatore, R lo scuote."),
    "Pointing Wii Remote": ("Mando de Wii apuntando", "画面に向けたWiiリモコン", "Wii Remote apontado",
        "Telecomando Wii puntato"),
    "Each GameCube controller plays as a Wii Remote pointed at the screen (port 1 as Wii Remote 1 and so on): the control stick moves the pointer, X is 1, Y is 2, the C-stick tilts it, R shakes it.": (
        "Cada mando de GameCube juega como un mando de Wii apuntando a la pantalla (el puerto 1 como el mando de Wii 1, y así sucesivamente): la palanca de control mueve el puntero, X es 1, Y es 2, la palanca C lo inclina, R lo agita.",
        "各ゲームキューブコントローラーが画面に向けて持ったWiiリモコンとして動きます（ポート1はWiiリモコン1、以下同様）。コントロールスティックでポインターを動かし、Xが1、Yが2、Cスティックで傾け、Rで振ります。",
        "Cada controle de GameCube joga como um Wii Remote apontado para a tela (a porta 1 como o Wii Remote 1 e assim por diante): o control stick move o ponteiro, X é o 1, Y é o 2, o C-stick o inclina, R o sacode.",
        "Ogni controller GameCube gioca come un telecomando Wii puntato verso lo schermo (la porta 1 come il telecomando Wii 1 e così via): la levetta di controllo muove il puntatore, X è l'1, Y è il 2, la levetta C lo inclina, R lo scuote."),
    "Don't show again": ("No volver a mostrar", "今後表示しない", "Não mostrar de novo", "Non mostrare più"),
    # Make an SD image and the code build picker (3.3)
    "Report sent: {1}": ("Informe enviado: {1}", "レポートを送信しました: {1}", "Relatório enviado: {1}", "Segnalazione inviata: {1}"),
    "SD image": ("Imagen SD", "SDイメージ", "Imagem SD", "Immagine SD"),
    "Looking at the build's files...": ("Revisando los archivos de la build...", "ビルドのファイルを調べています...", "Verificando os arquivos da build...", "Controllo dei file della build..."),
    "No SD image made": ("No se creó ninguna imagen SD", "SDイメージは作られませんでした", "Nenhuma imagem SD criada", "Nessuna immagine SD creata"),
    " and ": (" y ", "と", " e ", " e "),
    "RiftWii copies {1} into sd:/riftwii/{2} ({3}). The game then gets the image as its SD card, so it can be on the SD card too. This takes about {4} minutes.": ("RiftWii copia {1} en sd:/riftwii/{2} ({3}). El juego usa la imagen como su tarjeta SD, así que también puede estar en la tarjeta SD. Esto tarda unos {4} minutos.", "RiftWiiは{1}をsd:/riftwii/{2} ({3})にコピーします。ゲームはこのイメージをSDカードとして使うので、ゲームもSDカードに置けます。{4}分ほどかかります。", "O RiftWii copia {1} em sd:/riftwii/{2} ({3}). O jogo então usa a imagem como seu cartão SD, assim ele também pode ficar no cartão SD. Isso leva cerca de {4} minutos.", "RiftWii copia {1} in sd:/riftwii/{2} ({3}). Il gioco usa l'immagine come sua scheda SD, così può stare anche sulla scheda SD. Ci vogliono circa {4} minuti."),
    "It is saved in {1} parts, as a FAT32 card holds no file of 4 GB.": ("Se guarda en {1} partes, ya que una tarjeta en FAT32 no admite archivos de 4 GB.", "FAT32のカードは4 GBのファイルを保存できないため、{1}個に分けて保存されます。", "É salva em {1} partes, já que um cartão em FAT32 não suporta arquivos de 4 GB.", "È salvata in {1} parti, dato che una scheda in FAT32 non supporta file da 4 GB."),
    "It replaces the {1} there now.": ("Reemplaza el {1} que hay ahora.", "今ある{1}を置き換えます。", "Substitui o {1} que está lá agora.", "Sostituisce il {1} che c'è ora."),
    "Make an SD image?": ("¿Crear una imagen SD?", "SDイメージを作りますか?", "Criar uma imagem SD?", "Creare un'immagine SD?"),
    "Make it": ("Crearla", "作成", "Criar", "Creala"),
    "The SD card is too fragmented": ("La tarjeta SD está demasiado fragmentada", "SDカードの断片化がひどすぎます", "O cartão SD está fragmentado demais", "La scheda SD è troppo frammentata"),
    "The free space on the SD card is too scattered. {1} would be written in more than {2} pieces, which is more than RiftWii can follow, so the game would not start from it. Free up space or format the SD card (copy its files off first), then try again. Or build it anyway.": ("El espacio libre de la tarjeta SD está demasiado disperso. {1} se escribiría en más de {2} fragmentos, más de los que RiftWii puede seguir, así que el juego no arrancaría con ella. Libera espacio o formatea la tarjeta SD (copia antes sus archivos) y vuelve a intentarlo. O créala de todos modos.", "SDカードの空き領域が細かく散らばりすぎています。{1}は{2}個を超える断片に書き込まれ、RiftWiiが扱える数を超えるため、ゲームは起動しません。空き容量を作るかSDカードをフォーマットして(先にファイルをコピーしてください)、もう一度お試しください。このまま作成することもできます。", "O espaço livre do cartão SD está disperso demais. {1} seria gravada em mais de {2} pedaços, mais do que o RiftWii consegue seguir, então o jogo não iniciaria com ela. Libere espaço ou formate o cartão SD (copie os arquivos antes) e tente de novo. Ou crie assim mesmo.", "Lo spazio libero della scheda SD è troppo sparso. {1} verrebbe scritta in più di {2} pezzi, più di quelli che RiftWii può seguire, quindi il gioco non partirebbe. Libera spazio o formatta la scheda SD (prima copia i suoi file) e riprova. Oppure creala comunque."),
    "Build anyway": ("Crear igualmente", "このまま作成", "Criar mesmo assim", "Crea comunque"),
    "Making {1}": ("Creando {1}", "{1}を作成中", "Criando {1}", "Creazione di {1}"),
    "Stop": ("Detener", "中止", "Parar", "Interrompi"),
    "{1} minutes left": ("Faltan {1} minutos", "残り{1}分", "Faltam {1} minutos", "Mancano {1} minuti"),
    "{1} seconds left": ("Faltan {1} segundos", "残り{1}秒", "Faltam {1} segundos", "Mancano {1} secondi"),
    "Free space": ("Espacio libre", "空き容量", "Espaço livre", "Spazio libero"),
    "Stopped. Nothing was kept.": ("Detenido. No se guardó nada.", "中止しました。何も保存されませんでした。", "Interrompido. Nada foi guardado.", "Interrotto. Non è stato salvato nulla."),
    "{1} could not be made: {2}. Nothing was kept.": ("No se pudo crear {1}: {2}. No se guardó nada.", "{1}を作成できませんでした: {2}。何も保存されませんでした。", "Não foi possível criar {1}: {2}. Nada foi salvo.", "Impossibile creare {1}: {2}. Non è stato salvato nulla."),
    "GameCube": ("GameCube", "ゲームキューブ", "GameCube", "GameCube"),
    "Memory Card": ("Tarjeta de memoria", "メモリーカード", "Cartão de memória", "Memory Card"),
    "Build and play": ("Crear y jugar", "作ってプレイ", "Criar e jogar", "Crea e gioca"),
    "Stop making {1}?": ("¿Dejar de crear {1}?", "{1}の作成を中止しますか?", "Parar de criar {1}?", "Interrompere la creazione di {1}?"),
    "What is made so far is deleted. It can be made again later, from the start.": ("Lo creado hasta ahora se borra. Se puede volver a crear más tarde, desde el principio.", "ここまでに作った分は削除されます。あとで最初から作り直せます。", "O que foi criado até agora é apagado. Pode ser criado outra vez mais tarde, desde o início.", "Quanto creato finora viene eliminato. Si può ricreare più tardi, dall'inizio."),
    "Keep going": ("Continuar", "続ける", "Continuar", "Continua"),
    "{1} can't be built": ("No se puede crear {1}", "{1}を作れません", "Não é possível criar {1}", "Impossibile creare {1}"),
    "It is built from {1}, and RiftWii cannot open it on the SD card any more. Put it back in sd:/games and try again.": ("Se crea a partir de {1}, y RiftWii ya no puede abrirlo en la tarjeta SD. Vuelve a ponerlo en sd:/games e inténtalo otra vez.", "このゲームは{1}から作られますが、RiftWiiはSDカード上でそれを開けなくなりました。sd:/gamesに戻して、もう一度試してください。", "É criado a partir de {1}, e o RiftWii não consegue mais abri-lo no cartão SD. Coloque-o de volta em sd:/games e tente de novo.", "Viene creato da {1}, e RiftWii non riesce più ad aprirlo sulla scheda SD. Rimettilo in sd:/games e riprova."),
    "Building it needs {1} free on the SD card, and only {2} is free. Free some space and press Start again.": ("Crearlo necesita {1} libres en la tarjeta SD y solo hay {2}. Libera espacio y pulsa Iniciar otra vez.", "作るにはSDカードに{1}の空きが必要ですが、空きは{2}だけです。空き容量を増やして、もう一度スタートを押してください。", "Para criá-lo, são precisos {1} livres no cartão SD, e só há {2}. Libere espaço e aperte Jogar de novo.", "Per crearlo servono {1} liberi sulla scheda SD e ce ne sono solo {2}. Libera dello spazio e premi di nuovo Avvia."),
    "Build this game first?": ("¿Crear primero este juego?", "先にこのゲームを作りますか?", "Criar este jogo primeiro?", "Creare prima questo gioco?"),
    "Build {1} from your {2}? This happens once.": ("¿Crear {1} a partir de tu {2}? Solo se hace una vez.", "お持ちの{2}から{1}を作りますか? これは一度だけです。", "Criar {1} a partir do seu {2}? Isto só acontece uma vez.", "Creare {1} dal tuo {2}? Succede una volta sola."),
    "Needs {1}": ("Necesita {1}", "{1}必要", "Precisa de {1}", "Servono {1}"),
    "Once only": ("Una sola vez", "一度だけ", "Só uma vez", "Una volta sola"),
    "Build it": ("Crearlo", "作る", "Criar", "Crealo"),
    "Building {1}": ("Creando {1}", "{1}を作成中", "Criando {1}", "Creazione di {1}"),
    "Reading {1} and writing {2}": ("Leyendo {1} y escribiendo {2}", "{1}を読み込み、{2}を書き込み中", "Lendo {1} e gravando {2}", "Lettura di {1} e scrittura di {2}"),
    "{1} not built": ("{1} no se creó", "{1}は作られませんでした", "{1} não foi criado", "{1} non creato"),
    "Hold HOME and - for two seconds to leave the game.": ("Mantén HOME y - dos segundos para salir del juego.", "HOMEと-を2秒押し続けるとゲームをやめます。", "Segure HOME e - por dois segundos para sair do jogo.", "Tieni premuti HOME e - per due secondi per uscire dal gioco."),
    "Hold L, R, Z and Start for two seconds to leave the game.": ("Mantén L, R, Z y Start dos segundos para salir del juego.", "L、R、Z、スタートを2秒押し続けるとゲームをやめます。", "Segure L, R, Z e Start por dois segundos para sair do jogo.", "Tieni premuti L, R, Z e Start per due secondi per uscire dal gioco."),
    "{1}/{2}/{3}": ("{2}/{1}/{3}", "{3}/{1}/{2}", "{2}/{1}/{3}", "{2}/{1}/{3}"),
    "Not for European games": ("No para juegos europeos", "ヨーロッパのゲームには使えません", "Não para jogos europeus", "Non per giochi europei"),
    "Only with a component or HDMI cable: without one the picture stays black.": ("Solo con un cable de componentes o HDMI: sin él, la imagen se queda en negro.", "コンポーネントかHDMIのケーブルが必要です。ないと画面が黒いままになります。", "Só com um cabo componente ou HDMI: sem ele, a imagem fica preta.", "Solo con un cavo component o HDMI: senza, lo schermo resta nero."),
    "Turn on": ("Activar", "オンにする", "Ativar", "Attiva"),
    "Wii Remote and Nunchuk": ("Mando de Wii y Nunchuk", "Wiiリモコンとヌンチャク", "Wii Remote e Nunchuk", "Telecomando Wii e Nunchuk"),
    "Wii Remote, held sideways": ("Mando de Wii, en horizontal", "Wiiリモコン(横持ち)", "Wii Remote, na horizontal", "Telecomando Wii, in orizzontale"),
    "GameCube controls: {1}": ("Controles de GameCube: {1}", "ゲームキューブの操作: {1}", "Controles de GameCube: {1}", "Comandi GameCube: {1}"),
    "Its buttons are the game's own, as on a GameCube.": ("Sus botones son los del juego, como en una GameCube.", "ボタンはゲームキューブと同じです。", "Os botões são os do próprio jogo, como em um GameCube.", "I pulsanti sono quelli del gioco, come su un GameCube."),
    "Stick": ("Palanca", "スティック", "Analógico", "Levetta"),
    "C-stick": ("Stick C", "Cスティック", "Stick C", "Stick C"),
    "Saved {1}": ("Guardada el {1}", "保存日 {1}", "Salvo em {1}", "Salvato il {1}"),
    "{1} of {2} blocks free": ("{1} de {2} bloques libres", "{2}ブロック中{1}ブロックが空き", "{1} de {2} blocos livres", "{1} blocchi liberi su {2}"),
    "Working out the time left...": ("Calculando el tiempo restante...", "残り時間を計算しています...", "Calculando o tempo restante...", "Calcolo del tempo rimanente..."),
    "Stop building {1}?": ("¿Dejar de crear {1}?", "{1}の作成を中止しますか?", "Parar de criar {1}?", "Interrompere la creazione di {1}?"),
    "What is built so far is deleted. It can be built again later, from the start.": ("Lo creado hasta ahora se borra. Se puede volver a crear más tarde, desde el principio.", "ここまでに作った分は削除されます。あとで最初から作り直せます。", "O que foi criado até agora é apagado. Pode ser criado outra vez mais tarde, desde o início.", "Quanto creato finora viene eliminato. Si può ricreare più tardi, dall'inizio."),
    "{1} could not be built: {2}. Nothing was kept.": ("No se pudo crear {1}: {2}. No se guardó nada.", "{1}を作れませんでした: {2}。何も保存されませんでした。", "Não foi possível criar {1}: {2}. Nada foi salvo.", "Impossibile creare {1}: {2}. Non è stato salvato nulla."),
    "About a minute": ("Un minuto, más o menos", "約1分", "Cerca de um minuto", "Circa un minuto"),
    "About {1}-{2} minutes": ("Unos {1}-{2} minutos", "約{1}〜{2}分", "Cerca de {1}-{2} minutos", "Circa {1}-{2} minuti"),
    "The game stopped.": ("El juego se ha detenido.", "ゲームが止まりました。", "O jogo parou.", "Il gioco si è fermato."),
    "Press HOME or A to go back to RiftWii and send a problem report.": ("Pulsa HOME o A para volver a RiftWii y enviar un informe del problema.", "HOMEかAを押すとRiftWiiに戻り、問題の報告を送れます。", "Aperte HOME ou A para voltar ao RiftWii e enviar um relatório do problema.", "Premi HOME o A per tornare a RiftWii e inviare una segnalazione del problema."),
    "Press HOME or A to go back to the Homebrew Channel. RiftWii offers to send a problem report when it next starts.": ("Pulsa HOME o A para volver al Homebrew Channel. RiftWii ofrecerá enviar un informe del problema la próxima vez que se inicie.", "HOMEかAを押すとHomebrew Channelに戻ります。次にRiftWiiを起動すると、問題の報告を送るか聞かれます。", "Aperte HOME ou A para voltar ao Homebrew Channel. O RiftWii vai oferecer o envio de um relatório do problema na próxima vez que iniciar.", "Premi HOME o A per tornare all'Homebrew Channel. RiftWii proporrà di inviare una segnalazione del problema al prossimo avvio."),
    "Press HOME or A to go back to the Wii Menu. RiftWii offers to send a problem report when it next starts.": ("Pulsa HOME o A para volver al Menú de Wii. RiftWii ofrecerá enviar un informe del problema la próxima vez que se inicie.", "HOMEかAを押すとWiiメニューに戻ります。次にRiftWiiを起動すると、問題の報告を送るか聞かれます。", "Aperte HOME ou A para voltar ao Menu Wii. O RiftWii vai oferecer o envio de um relatório do problema na próxima vez que iniciar.", "Premi HOME o A per tornare al Menu Wii. RiftWii proporrà di inviare una segnalazione del problema al prossimo avvio."),
    "Turn the Wii off and on again. RiftWii offers to send a problem report when it next starts.": ("Apaga la Wii y vuelve a encenderla. RiftWii ofrecerá enviar un informe del problema la próxima vez que se inicie.", "Wiiの電源を切って、もう一度入れてください。次にRiftWiiを起動すると、問題の報告を送るか聞かれます。", "Desligue o Wii e ligue de novo. O RiftWii vai oferecer o envio de um relatório do problema na próxima vez que iniciar.", "Spegni e riaccendi la Wii. RiftWii proporrà di inviare una segnalazione del problema al prossimo avvio."),
    "Called from": ("Llamado desde", "呼び出し元", "Chamado de", "Chiamato da"),
    "Hold HOME for two seconds to leave the game.": ("Mantén HOME dos segundos para salir del juego.", "HOMEを2秒押し続けるとゲームをやめます。", "Segure HOME por dois segundos para sair do jogo.", "Tieni premuto HOME per due secondi per uscire dal gioco."),
    "1 block": ("1 bloque", "1ブロック", "1 bloco", "1 blocco"),
    "{1} blocks": ("{1} bloques", "{1}ブロック", "{1} blocos", "{1} blocchi"),
    "Add a save": ("Añadir una partida", "セーブを追加", "Adicionar um save", "Aggiungi un salvataggio"),
    "Add a save from the SD card": ("Añadir una partida desde la tarjeta SD", "SDカードからセーブを追加", "Adicionar um save do cartão SD", "Aggiungi un salvataggio dalla scheda SD"),
    "Restore an older save": ("Restaurar una partida anterior", "前のセーブに戻す", "Restaurar um save anterior", "Ripristina un salvataggio precedente"),
    "Go back to how your save was on a day you pick.": ("Vuelve a tu partida tal como estaba el día que elijas.", "選んだ日のセーブの状態に戻します。", "Volte o seu save para como estava no dia que você escolher.", "Riporta il salvataggio a com'era nel giorno che scegli."),
    "Go back to how the shared memory card was on a day you pick, for every game on it.": ("Vuelve a la tarjeta de memoria compartida tal como estaba el día que elijas, para todos sus juegos.", "選んだ日の共有メモリーカードの状態に戻します。カードのすべてのゲームが戻ります。", "Volte o cartão de memória compartilhado para como estava no dia que você escolher, para todos os jogos nele.", "Riporta la Memory Card condivisa a com'era nel giorno che scegli, per tutti i giochi che contiene."),
    "Press A to put this game's save back to how it was then.": ("Pulsa A para devolver la partida de este juego a como estaba entonces.", "Aボタンで、このゲームのセーブをその時の状態に戻します。", "Aperte A para voltar o save deste jogo para como estava então.", "Premi A per riportare il salvataggio di questo gioco a com'era allora."),
    "Press A to put the shared memory card back to how it was then, for every game on it.": ("Pulsa A para devolver la tarjeta de memoria compartida a como estaba entonces, para todos sus juegos.", "Aボタンで、共有メモリーカードをその時の状態に戻します。カードのすべてのゲームが戻ります。", "Aperte A para voltar o cartão de memória compartilhado para como estava então, para todos os jogos nele.", "Premi A per riportare la Memory Card condivisa a com'era allora, per tutti i giochi che contiene."),
    "Restore": ("Restaurar", "戻す", "Restaurar", "Ripristina"),
    "Save restored": ("Partida restaurada", "セーブを戻しました", "Save restaurado", "Salvataggio ripristinato"),
    "The memory card is as it was on {1}. The save from before is kept among the older saves, so you can go back to it.": ("La tarjeta de memoria está como el {1}. La partida de antes se guarda entre las partidas anteriores, para que puedas volver a ella.", "メモリーカードは{1}の状態になりました。戻す前のセーブは前のセーブの一覧に残るので、あとで戻せます。", "O cartão de memória está como era em {1}. O save de antes fica entre os saves anteriores, para você poder voltar a ele.", "La Memory Card è com'era il {1}. Il salvataggio di prima resta tra i salvataggi precedenti, così puoi tornarci."),
    "Save not restored": ("Partida no restaurada", "セーブを戻せませんでした", "Save não restaurado", "Salvataggio non ripristinato"),
    "RiftWii could not read that copy.": ("RiftWii no ha podido leer esa copia.", "RiftWiiはそのコピーを読めませんでした。", "O RiftWii não conseguiu ler essa cópia.", "RiftWii non è riuscito a leggere quella copia."),
    "That copy is damaged, so your save was not changed.": ("Esa copia está dañada, así que tu partida no ha cambiado.", "そのコピーは壊れているため、セーブは変わっていません。", "Essa cópia está danificada, então o seu save não foi alterado.", "Quella copia è danneggiata, quindi il salvataggio non è cambiato."),
    "RiftWii could not keep a copy of the save as it is now, so it was not changed: {1}": ("RiftWii no ha podido guardar una copia de la partida tal como está ahora, así que no ha cambiado: {1}", "RiftWiiは今のセーブのコピーを残せなかったため、セーブは変わっていません: {1}", "O RiftWii não conseguiu guardar uma cópia do save como está agora, então ele não foi alterado: {1}", "RiftWii non è riuscito a conservare una copia del salvataggio attuale, quindi non è cambiato: {1}"),
    "RiftWii could not write the memory card: {1}": ("RiftWii no ha podido escribir la tarjeta de memoria: {1}", "RiftWiiはメモリーカードに書き込めませんでした: {1}", "O RiftWii não conseguiu gravar o cartão de memória: {1}", "RiftWii non è riuscito a scrivere la Memory Card: {1}"),
    "Memory card full": ("Tarjeta llena", "カードがいっぱい", "Cartão cheio", "Scheda piena"),
    "Restore this save?": ("¿Restaurar esta partida?", "このセーブに戻しますか?", "Restaurar este save?", "Ripristinare questo salvataggio?"),
    "Your save goes back to how it was on {1}. Your save as it is now is kept as a copy first, so you can come back to it.": ("Tu partida vuelve a como estaba el {1}. Antes se guarda una copia de tu partida tal como está ahora, para que puedas volver a ella.", "セーブが{1}の状態に戻ります。今のセーブは先にコピーとして残るので、あとで戻せます。", "Seu save volta a ser como era em {1}. O save como está agora é guardado antes como cópia, para você poder voltar a ele.", "Il salvataggio torna a com'era il {1}. Prima viene conservata una copia del salvataggio attuale, così puoi tornarci."),
    "Every game's save on the shared memory card goes back to how it was on {1}. How they are now is kept as a copy first, so you can come back to them.": ("Las partidas de todos los juegos de la tarjeta de memoria compartida vuelven a como estaban el {1}. Antes se guarda una copia de cómo están ahora, para que puedas volver a ellas.", "共有メモリーカードのすべてのゲームのセーブが{1}の状態に戻ります。今の状態は先にコピーとして残るので、あとで戻せます。", "Os saves de todos os jogos no cartão de memória compartilhado voltam a ser como eram em {1}. Como estão agora é guardado antes como cópia, para você poder voltar a eles.", "I salvataggi di tutti i giochi sulla Memory Card condivisa tornano a com'erano il {1}. Prima viene conservata una copia di come sono ora, così puoi tornarci."),
    "(before you restored)": ("(antes de restaurar)", "(戻す前)", "(antes de restaurar)", "(prima del ripristino)"),
    "1 save": ("1 partida", "セーブ1個", "1 save", "1 salvataggio"),
    "{1} saves": ("{1} partidas", "セーブ{1}個", "{1} saves", "{1} salvataggi"),
    "RiftWii keeps a copy each time you start the game.": ("RiftWii guarda una copia cada vez que inicias el juego.", "ゲームを起動するたびに、RiftWiiがコピーを残します。", "O RiftWii guarda uma cópia toda vez que você inicia o jogo.", "RiftWii conserva una copia ogni volta che avvii il gioco."),
    "Bring your Dolphin saves": ("Traer tus partidas de Dolphin", "Dolphinのセーブを持ってくる", "Trazer seus saves do Dolphin", "Porta i salvataggi di Dolphin"),
    "Copy every save from Dolphin's GC folder in one go.": ("Copia todas las partidas de la carpeta GC de Dolphin de una vez.", "DolphinのGCフォルダにあるセーブをすべて一度にコピーします。", "Copia de uma vez todos os saves da pasta GC do Dolphin.", "Copia in un colpo solo tutti i salvataggi dalla cartella GC di Dolphin."),
    "To bring all of Dolphin's saves at once, copy its GC folder (in Dolphin: File > Open User Folder) to {1}.": ("Para traer todas las partidas de Dolphin a la vez, copia su carpeta GC (en Dolphin: File > Open User Folder) en {1}.", "Dolphinのセーブをまとめて持ってくるには、そのGCフォルダ(Dolphinの「File > Open User Folder」)を{1}にコピーしてください。", "Para trazer todos os saves do Dolphin de uma vez, copie a pasta GC dele (no Dolphin: File > Open User Folder) para {1}.", "Per portare tutti i salvataggi di Dolphin in una volta, copia la sua cartella GC (in Dolphin: File > Open User Folder) in {1}."),
    "Added: {1}. Already on the card, so skipped: {2}.": ("Añadidas: {1}. Ya estaban en la tarjeta y se omitieron: {2}.", "追加: {1}。カードにすでにあるためスキップ: {2}。", "Adicionados: {1}. Já estavam no cartão, então foram pulados: {2}.", "Aggiunti: {1}. Già sulla scheda, quindi saltati: {2}."),
    "Could not be used: {1}.": ("No se pudieron usar: {1}.", "使えなかったもの: {1}。", "Não puderam ser usados: {1}.", "Non utilizzabili: {1}."),
    "The memory card is full, so the rest did not fit.": ("La tarjeta de memoria está llena, así que el resto no cabió.", "メモリーカードがいっぱいで、残りは入りませんでした。", "O cartão de memória está cheio, então o restante não coube.", "La Memory Card è piena, quindi il resto non c'è stato."),
    "No saves from Dolphin": ("Sin partidas de Dolphin", "Dolphinのセーブがありません", "Nenhum save do Dolphin", "Nessun salvataggio di Dolphin"),
    "RiftWii found no saves for this memory card in {1}. Copy Dolphin's GC folder there (in Dolphin: File > Open User Folder, then GC): it holds the USA, EUR and JAP folders.": ("RiftWii no ha encontrado partidas para esta tarjeta de memoria en {1}. Copia allí la carpeta GC de Dolphin (en Dolphin: File > Open User Folder, luego GC): contiene las carpetas USA, EUR y JAP.", "{1}にこのメモリーカード用のセーブが見つかりません。DolphinのGCフォルダ(Dolphinの「File > Open User Folder」の中のGC。USA、EUR、JAPのフォルダが入っています)をそこにコピーしてください。", "O RiftWii não encontrou saves para este cartão de memória em {1}. Copie a pasta GC do Dolphin para lá (no Dolphin: File > Open User Folder, depois GC): ela contém as pastas USA, EUR e JAP.", "RiftWii non ha trovato salvataggi per questa Memory Card in {1}. Copiaci la cartella GC di Dolphin (in Dolphin: File > Open User Folder, poi GC): contiene le cartelle USA, EUR e JAP."),
    "Bring your Dolphin saves?": ("¿Traer tus partidas de Dolphin?", "Dolphinのセーブを持ってきますか?", "Trazer seus saves do Dolphin?", "Portare i salvataggi di Dolphin?"),
    "RiftWii found {1} files in Dolphin's folder. Their saves are copied to this memory card, and the ones it has already are left alone. The card is kept as a copy first, so Restore an older save can undo it.": ("RiftWii ha encontrado {1} archivos en la carpeta de Dolphin. Sus partidas se copian a esta tarjeta de memoria y las que ya tiene no se tocan. Antes se guarda una copia de la tarjeta, así que Restaurar una partida anterior puede deshacerlo.", "Dolphinのフォルダに{1}個のファイルが見つかりました。そのセーブをこのメモリーカードにコピーします。すでにあるセーブはそのままです。先にカードのコピーを残すので、「前のセーブに戻す」で元に戻せます。", "O RiftWii encontrou {1} arquivos na pasta do Dolphin. Os saves deles são copiados para este cartão de memória, e os que ele já tem ficam como estão. Uma cópia do cartão é guardada antes, então Restaurar um save anterior pode desfazer isso.", "RiftWii ha trovato {1} file nella cartella di Dolphin. I loro salvataggi vengono copiati su questa Memory Card e quelli già presenti restano come sono. Prima viene fatta una copia della scheda, quindi Ripristina un salvataggio precedente può annullare tutto."),
    "Bring them": ("Traerlas", "持ってくる", "Trazer", "Portale"),
    "Saves not brought": ("Partidas no traídas", "セーブを持ってこられませんでした", "Saves não trazidos", "Salvataggi non portati"),
    "RiftWii could not keep a copy of the memory card, so it was not changed: {1}": ("RiftWii no ha podido guardar una copia de la tarjeta de memoria, así que no se cambió: {1}", "メモリーカードのコピーを残せなかったため、変更していません: {1}", "O RiftWii não conseguiu guardar uma cópia do cartão de memória, então ele não foi alterado: {1}", "RiftWii non è riuscito a conservare una copia della Memory Card, quindi non è stata modificata: {1}"),
    "Nothing new to add": ("Nada nuevo que añadir", "追加するものはありません", "Nada novo para adicionar", "Niente di nuovo da aggiungere"),
    "Dolphin saves brought": ("Partidas de Dolphin traídas", "Dolphinのセーブを持ってきました", "Saves do Dolphin trazidos", "Salvataggi di Dolphin portati"),
    "Some files were left out because there were too many.": ("Se omitieron algunos archivos porque eran demasiados.", "多すぎたため、一部のファイルは除きました。", "Alguns arquivos ficaram de fora porque eram demais.", "Alcuni file sono stati esclusi perché erano troppi."),
    "Some files will be left out because there are too many.": ("Se omitirán algunos archivos porque son demasiados.", "多すぎるため、一部のファイルは除きます。", "Alguns arquivos ficarão de fora porque são demais.", "Alcuni file saranno esclusi perché sono troppi."),
    "Shared Memory Card": ("Tarjeta de memoria compartida", "共有メモリーカード", "Cartão de memória compartilhado", "Memory Card condivisa"),
    "The shared memory card is made the first time a game that uses it starts: {1}.": ("La tarjeta de memoria compartida se crea la primera vez que arranca un juego que la usa: {1}.", "共有メモリーカードは、それを使うゲームを初めて起動したときに作られます: {1}", "O cartão de memória compartilhado é criado na primeira vez que um jogo que o usa é iniciado: {1}.", "La Memory Card condivisa viene creata la prima volta che si avvia un gioco che la usa: {1}."),
    "Memory card": ("Tarjeta de memoria", "メモリーカード", "Cartão de memória", "Memory Card"),
    "About this": ("Acerca de esto", "説明", "Sobre isto", "Informazioni"),
    "Save to this game's SD card, a shared SD card, or a real card in slot A (original Wii only).": (
        "Guarda en la tarjeta SD de este juego, una SD compartida o una tarjeta real en la ranura A (solo Wii original).",
        "このゲームのSDカード、共有SDカード、またはスロットAの実物のカードにセーブします（初代Wiiのみ）。",
        "Salva no cartão SD deste jogo, em um SD compartilhado ou em um cartão real no slot A (só no Wii original).",
        "Salva sulla scheda SD del gioco, su una SD condivisa o su una scheda reale nello slot A (solo Wii originale).",
    ),
    "Switching copies no saves: they stay on the other card. Move them with Copy to the SD card and Add a save from the SD card on the Saves page. Japanese games have a shared card of their own.": ("Al cambiar no se copian partidas: se quedan en la otra tarjeta. Muévelas con Copiar a la tarjeta SD y Añadir una partida desde la tarjeta SD en la página de partidas. Los juegos japoneses tienen su propia tarjeta compartida.", "切り替えてもセーブはコピーされず、もう一方のカードに残ります。セーブのページの「SDカードにコピー」と「SDカードからセーブを追加」で移せます。日本のゲームは専用の共有カードを使います。", "Trocar não copia saves: eles ficam no outro cartão. Mova-os com Copiar para o cartão SD e Adicionar um save do cartão SD na página de saves. Os jogos japoneses têm o seu próprio cartão compartilhado.", "Cambiando non si copia nulla: i salvataggi restano sull'altra scheda. Spostali con Copia sulla scheda SD e Aggiungi un salvataggio dalla scheda SD nella pagina dei salvataggi. I giochi giapponesi hanno la loro scheda condivisa."),
    "Switch": ("Cambiar", "切り替える", "Trocar", "Cambia"),
    "Shared": ("Compartida", "共有", "Compartilhado", "Condivisa"),
    "This game's own": ("La de este juego", "このゲーム専用", "Só deste jogo", "Solo di questo gioco"),
    "Adds a .gci save file from {1}.": ("Añade un archivo de partida .gci de {1}.", "{1}から.gciのセーブファイルを追加します。", "Adiciona um arquivo de save .gci de {1}.", "Aggiunge un file di salvataggio .gci da {1}."),
    "As a save file for Dolphin": ("Como archivo de partida, para Dolphin", "セーブファイルとして (Dolphin用)", "Como arquivo de save, para o Dolphin", "Come file di salvataggio, per Dolphin"),
    "Copy to the SD card": ("Copiar a la tarjeta SD", "SDカードにコピー", "Copiar para o cartão SD", "Copia sulla scheda SD"),
    "Delete": ("Borrar", "削除", "Apagar", "Elimina"),
    "Delete {1}?": ("¿Borrar {1}?", "{1}を削除しますか?", "Apagar {1}?", "Eliminare {1}?"),
    "From this memory card": ("De esta tarjeta de memoria", "このメモリーカードから", "Deste cartão de memória", "Da questa Memory Card"),
    "It is gone from the memory card for good. Copy it to the SD card first to keep it.": ("Desaparece de la tarjeta de memoria para siempre. Cópiala antes a la tarjeta SD para conservarla.", "メモリーカードから完全に消えます。残すには先にSDカードにコピーしてください。", "Ele some do cartão de memória para sempre. Copie-o para o cartão SD antes, para mantê-lo.", "Sparisce dalla Memory Card per sempre. Copialo prima sulla scheda SD per tenerlo."),
    "Keep it": ("Conservarla", "残す", "Manter", "Tienilo"),
    "Memory card damaged": ("Tarjeta de memoria dañada", "メモリーカードが壊れています", "Cartão de memória danificado", "Memory Card danneggiata"),
    "Memory card not changed": ("Tarjeta de memoria sin cambios", "メモリーカードは変更されていません", "Cartão de memória sem alterações", "Memory Card non modificata"),
    "No memory card yet": ("Aún no hay tarjeta de memoria", "メモリーカードはまだありません", "Ainda não há cartão de memória", "Ancora nessuna Memory Card"),
    "No saves on the SD card": ("No hay partidas en la tarjeta SD", "SDカードにセーブがありません", "Sem saves no cartão SD", "Nessun salvataggio sulla scheda SD"),
    "Press A to add this save to the memory card.": ("Pulsa A para añadir esta partida a la tarjeta de memoria.", "Aを押すと、このセーブをメモリーカードに追加します。", "Aperte A para adicionar este save ao cartão de memória.", "Premi A per aggiungere questo salvataggio alla Memory Card."),
    "Press A to see its saves.": ("Pulsa A para ver sus partidas.", "Aを押すとセーブを見られます。", "Aperte A para ver os saves.", "Premi A per vedere i salvataggi."),
    "Put .gci save files (from Dolphin, Nintendont or another card) in {1}, then try again.": ("Pon archivos de partida .gci (de Dolphin, Nintendont u otra tarjeta) en {1} y vuelve a intentarlo.", ".gciのセーブファイル(Dolphin、Nintendont、別のカードのもの)を{1}に入れてから、もう一度試してください。", "Coloque arquivos de save .gci (do Dolphin, do Nintendont ou de outro cartão) em {1} e tente de novo.", "Metti dei file di salvataggio .gci (da Dolphin, Nintendont o un'altra scheda) in {1}, poi riprova."),
    "Save copied": ("Partida copiada", "セーブをコピーしました", "Save copiado", "Salvataggio copiato"),
    "Save not added": ("Partida no añadida", "セーブは追加されませんでした", "Save não adicionado", "Salvataggio non aggiunto"),
    "Save not copied": ("Partida no copiada", "セーブはコピーされませんでした", "Save não copiado", "Salvataggio non copiato"),
    "Save not deleted": ("Partida no borrada", "セーブは削除されませんでした", "Save não apagado", "Salvataggio non eliminato"),
    "This game's memory card is made the first time the game starts: {1}.": ("La tarjeta de memoria de este juego se crea la primera vez que se inicia: {1}.", "このゲームのメモリーカードは、ゲームを初めて始めたときに作られます: {1}。", "O cartão de memória deste jogo é criado na primeira vez que o jogo inicia: {1}.", "La Memory Card di questo gioco viene creata al primo avvio del gioco: {1}."),
    "This save is damaged: its blocks do not add up. It can only be deleted.": ("Esta partida está dañada: sus bloques no cuadran. Solo se puede borrar.", "このセーブは壊れています: ブロックが合いません。削除しかできません。", "Este save está danificado: os blocos não batem. Só pode ser apagado.", "Questo salvataggio è danneggiato: i blocchi non tornano. Si può solo eliminare."),
    "It is {1}.": ("Es {1}.", "{1}です。", "É {1}.", "È {1}."),
    "RiftWii cannot read {1}: it is damaged or is not a GameCube memory card.": ("RiftWii no puede leer {1}: está dañada o no es una tarjeta de memoria de GameCube.", "RiftWiiは{1}を読めません。壊れているか、ゲームキューブのメモリーカードではありません。", "O RiftWii não consegue ler {1}: está danificado ou não é um cartão de memória de GameCube.", "RiftWii non riesce a leggere {1}: è danneggiata o non è una memory card GameCube."),
    "RiftWii could not read {1}.": ("RiftWii no pudo leer {1}.", "RiftWiiは{1}を読めませんでした。", "O RiftWii não conseguiu ler {1}.", "RiftWii non è riuscito a leggere {1}."),
    "RiftWii could not write {1}.": ("RiftWii no pudo escribir {1}.", "RiftWiiは{1}を書き込めませんでした。", "O RiftWii não conseguiu escrever {1}.", "RiftWii non è riuscito a scrivere {1}."),
    "Not made yet": ("Aún no creado", "まだ作られていません", "Ainda não criado", "Non ancora creato"),
    "A GameCube game goes in a folder of its own in games, as games/<its ID>/game.iso, on the SD card or USB drive.": ("Un juego de GameCube va en su propia carpeta dentro de games, como games/<su ID>/game.iso, en la tarjeta SD o el USB.", "ゲームキューブのゲームは、SDカードかUSBドライブのgamesの中に専用のフォルダを作り、games/<ID>/game.isoとして入れます。", "Um jogo de GameCube vai numa pasta própria dentro de games, como games/<seu ID>/game.iso, no cartão SD ou no USB.", "Un gioco GameCube va in una cartella tutta sua dentro games, come games/<il suo ID>/game.iso, sulla scheda SD o sull'unità USB."),
    "Loading speed": ("Carga", "読み込み速度", "Carregamento", "Caricamento"),
    "Fast": ("Rápida", "高速", "Rápida", "Veloce"),
    "As on a GameCube (slower)": ("Como en una GameCube (más lenta)", "ゲームキューブと同じ (遅い)", "Como em um GameCube (mais lenta)", "Come su un GameCube (più lenta)"),
    "480p picture": ("Imagen en 480p", "480pの映像", "Imagem em 480p", "Immagine in 480p"),
    "On (480p)": ("Sí (480p)", "オン (480p)", "Sim (480p)", "Sì (480p)"),
    "Widescreen": ("Panorámico", "ワイド画面", "Widescreen", "Panoramico"),
    "16:9 isn't available for this game yet.": ("El 16:9 aún no está disponible para este juego.", "このゲームではまだ16:9を使えません。", "O 16:9 ainda não está disponível para este jogo.", "Il 16:9 non è ancora disponibile per questo gioco."),
    "Not for this game": ("No para este juego", "このゲームには使えません", "Não para este jogo", "Non per questo gioco"),
    "Controls": ("Controles", "操作", "Controles", "Comandi"),
    "SD image made": ("Imagen SD creada", "SDイメージを作成しました", "Imagem SD criada", "Immagine SD creata"),
    "{1} is in sd:/riftwii, and the build in it is turned on: the game gets the image as its SD card.": ("{1} está en sd:/riftwii y la build que contiene está activada: el juego usa la imagen como su tarjeta SD.", "{1}はsd:/riftwiiにあり、中のビルドはオンになっています: ゲームはこのイメージをSDカードとして使います。", "{1} está em sd:/riftwii e a build dentro dela está ativada: o jogo usa a imagem como seu cartão SD.", "{1} è in sd:/riftwii e la build al suo interno è attivata: il gioco usa l'immagine come sua scheda SD."),
    "Remove from the list": ("Quitar de la lista", "一覧から削除", "Remover da lista", "Rimuovi dall'elenco"),
    "Add a code build...": ("Añadir una build de códigos...", "コードビルドを追加...", "Adicionar uma build de códigos...", "Aggiungi una build di codici..."),
    "..  (up a folder)": ("..  (subir una carpeta)", "..  (上のフォルダへ)", "..  (subir uma pasta)", "..  (sali di una cartella)"),
    "Pick": ("Elegir", "選択", "Escolher", "Scegli"),
    "Nothing here": ("No hay nada aquí", "ここには何もありません", "Nada aqui", "Non c'è niente qui"),
    "Add a code build": ("Añadir una build de códigos", "コードビルドを追加", "Adicionar uma build de códigos", "Aggiungi una build di codici"),
    "Achievement unlocked: License Enthusiast": ("Logro desbloqueado: Entusiasta de las licencias", "実績解除: ライセンスマニア", "Conquista desbloqueada: Entusiasta de licenças", "Obiettivo sbloccato: Appassionato di licenze"),
    "Congratulations! You read all 5,644 words of the GNU GPL, version 3. Are you really that bored? Respect to the developers whose work RiftWii builds on: every one of you is credited above. The GPL is there to protect people who share their code, not to be waved around only when it's handy for picking a fight. Your reward: absolutely nothing, as the license says (\"WITHOUT ANY WARRANTY\").": ("¡Enhorabuena! Has leído las 5644 palabras de la GNU GPL, versión 3. ¿De verdad estás tan aburrido? Respeto a los desarrolladores en cuyo trabajo se basa RiftWii: cada uno de vosotros aparece en los créditos de arriba. La GPL está para proteger a quienes comparten su código, no para blandirla solo cuando conviene para buscar pelea. Tu recompensa: absolutamente nada, como dice la licencia (\"WITHOUT ANY WARRANTY\").", "おめでとうございます! GNU GPL バージョン3の全5,644語を読みましたね。そんなに暇だったんですか? RiftWiiが基盤としている開発者の皆さんに敬意を: 上に全員の名前がクレジットされています。GPLはコードを共有する人々を守るためのものであり、喧嘩を売るのに都合がいいときだけ振りかざすものではありません。ご褒美: ライセンスにある通り、まったく何もありません (\"WITHOUT ANY WARRANTY\")。", "Parabéns! Você leu todas as 5.644 palavras da GNU GPL, versão 3. Está tão entediado assim? Nosso respeito aos desenvolvedores em cujo trabalho o RiftWii se baseia: cada um de vocês está creditado acima. A GPL existe para proteger quem compartilha seu código, não para ser brandida só quando convém para arrumar briga. Sua recompensa: absolutamente nada, como diz a licença (\"WITHOUT ANY WARRANTY\").", "Congratulazioni! Hai letto tutte le 5.644 parole della GNU GPL, versione 3. Ti annoi davvero così tanto? Rispetto agli sviluppatori sul cui lavoro si basa RiftWii: ognuno di voi è accreditato sopra. La GPL serve a proteggere chi condivide il proprio codice, non a essere sbandierata solo quando fa comodo per attaccare briga. La tua ricompensa: assolutamente nulla, come dice la licenza (\"WITHOUT ANY WARRANTY\")."),
    "Fair enough": ("Me parece justo", "ごもっとも", "Justo", "Ci sta"),
    "Only a build in a folder can go into an image.": ("Solo una build en una carpeta puede ir en una imagen.", "イメージに入れられるのは、フォルダ内のビルドだけです。", "Só uma build em uma pasta pode ir para uma imagem.", "Solo una build in una cartella può andare in un'immagine."),
    "The build cannot go into an image: {1}.": ("La build no puede ir en una imagen: {1}.", "ビルドをイメージに入れられません: {1}。", "A build não pode ir para uma imagem: {1}.", "La build non può andare in un'immagine: {1}."),
    "The image needs {1} on the SD card and {2} is free. Make room (or use a bigger card) and try again.": ("La imagen necesita {1} en la tarjeta SD y hay {2} libres. Haz espacio (o usa una tarjeta más grande) y vuelve a intentarlo.", "イメージにはSDカードに{1}が必要ですが、空きは{2}です。空きを作るか、大きいカードを使って、もう一度試してください。", "A imagem precisa de {1} no cartão SD e há {2} livres. Libere espaço (ou use um cartão maior) e tente de novo.", "L'immagine richiede {1} sulla scheda SD e ci sono {2} liberi. Fai spazio (o usa una scheda più grande) e riprova."),
    "Cannot replace {1}.": ("No se puede reemplazar {1}.", "{1}を置き換えられません。", "Não é possível substituir {1}.", "Impossibile sostituire {1}."),
    "{1} has folders too deep to copy.": ("{1} tiene carpetas demasiado profundas para copiarlas.", "{1}には深すぎてコピーできないフォルダがあります。", "{1} tem pastas profundas demais para copiar.", "{1} ha cartelle troppo profonde da copiare."),
    "Cannot read sd:{1}.": ("No se puede leer sd:{1}.", "sd:{1} を読み込めません。", "Não é possível ler sd:{1}.", "Impossibile leggere sd:{1}."),
    "The build has more than {1} files.": ("La build tiene más de {1} archivos.", "ビルドのファイル数が{1}個を超えています。", "A build tem mais de {1} arquivos.", "La build ha più di {1} file."),
    # The Disc Channel tile (3.3.7), the channel update (3.3.8), the menu font fallback (3.3.9)
    "Disc Channel": ("Canal Disco", "ディスクドライブチャンネル", "Canal Disco", "Canale Disco"),
    "Would you like the Disc Channel to appear on the home screen?": (
        "¿Quieres que el Canal Disco aparezca en la pantalla de Inicio?",
        "ディスクドライブチャンネルをホームに表示しますか?",
        "Quer que o Canal Disco apareça na tela de Início?",
        "Vuoi che il Canale Disco compaia nella Home?"),
    "Yes": ("Sí", "はい", "Sim", "Sì"),
    "No": ("No", "いいえ", "Não", "No"),
    "The Wii Menu's font needs hardware access or a d2x cIOS, and neither worked this time, so RiftWii's font is used. Start RiftWii from an up to date Homebrew Channel or the RiftWii channel (version 9).": (
        "La fuente del Menú de Wii necesita acceso al hardware o un cIOS d2x, y esta vez no funcionó ninguno, así que se usa la fuente de RiftWii. Inicia RiftWii desde un Homebrew Channel actualizado o desde el canal de RiftWii (versión 9).",
        "Wiiメニューのフォントにはハードウェアへのアクセスかd2x cIOSが必要ですが、今回はどちらも使えなかったため、RiftWiiのフォントを使います。最新のHomebrew ChannelかRiftWiiチャンネル (バージョン9) からRiftWiiを起動してください。",
        "A fonte do Menu do Wii precisa de acesso ao hardware ou de um cIOS d2x, e nenhum funcionou desta vez, então a fonte da RiftWii é usada. Inicie a RiftWii por um Homebrew Channel atualizado ou pelo canal da RiftWii (versão 9).",
        "Il carattere del Menu Wii richiede l'accesso all'hardware o un cIOS d2x, e questa volta nessuno dei due ha funzionato, quindi si usa il carattere di RiftWii. Avvia RiftWii da un Homebrew Channel aggiornato o dal canale RiftWii (versione 9)."),
    # Menu text added in 2610-151 to 2610-168
    "A to Z": (
        "De la A a la Z",
        "A〜Z",
        "De A a Z",
        "Dalla A alla Z"),
    "Change": (
        "Cambiar",
        "変更",
        "Mudar",
        "Cambia"),
    "Check each cIOS": (
        "Probar cada cIOS",
        "cIOSを1つずつ確認",
        "Testar cada cIOS",
        "Prova ogni cIOS"),
    "Check each cIOS?": (
        "¿Probar cada cIOS?",
        "cIOSを1つずつ確認しますか?",
        "Testar cada cIOS?",
        "Provare ogni cIOS?"),
    "Checking the USB ports": (
        "Comprobando los puertos USB",
        "USBポートを確認しています",
        "Verificando as portas USB",
        "Controllo delle porte USB"),
    "Downloaded: still {1} cheats, the list was already the latest.": (
        "Descargado: siguen siendo {1} trucos, la lista ya era la más reciente.",
        "ダウンロード完了: チートは{1}個のまま。リストは最新でした。",
        "Baixado: continuam {1} trapaças, a lista já era a mais recente.",
        "Scaricato: ancora {1} trucchi, l'elenco era già il più recente."),
    "Downloaded: {1} cheats now ({2} before).": (
        "Descargado: ahora {1} trucos (antes {2}).",
        "ダウンロード完了: チートは{1}個になりました (前は{2}個)。",
        "Baixado: agora {1} trapaças (antes {2}).",
        "Scaricato: ora {1} trucchi (prima {2})."),
    "Front": (
        "Delante",
        "前",
        "Frente",
        "Davanti"),
    "GameCube rumble": (
        "Vibración de GameCube",
        "ゲームキューブの振動",
        "Vibração do GameCube",
        "Vibrazione GameCube"),
    "Games from": (
        "Juegos de",
        "ゲームの場所",
        "Jogos de",
        "Giochi da"),
    "Games from the SD card or a USB drive run on a d2x cIOS, not on the menu's IOS 58. RiftWii restarts, asks each IOS whether it sees the adapter where it is plugged in now, and shows the answer on Home. Then send a problem report.": (
        "Los juegos de la tarjeta SD o de una unidad USB se ejecutan con un cIOS d2x, no con el IOS 58 del menú. RiftWii se reinicia, pregunta a cada IOS si ve el adaptador donde está conectado ahora y muestra la respuesta en Inicio. Después, envía un informe de problemas.",
        "SDカードやUSBドライブのゲームは、メニューのIOS 58ではなくd2x cIOSで動きます。RiftWiiが再起動し、今つないでいる場所のアダプターが見えるかを各IOSに確かめ、結果をホームに表示します。そのあと問題の報告を送ってください。",
        "Jogos do cartão SD ou de uma unidade USB rodam num cIOS d2x, não no IOS 58 do menu. O RiftWii reinicia, pergunta a cada IOS se ele vê o adaptador onde está ligado agora e mostra a resposta no Início. Depois, envie um relatório de problema.",
        "I giochi dalla scheda SD o da un'unità USB girano su un cIOS d2x, non sull'IOS 58 del menu. RiftWii si riavvia, chiede a ogni IOS se vede l'adattatore dove è collegato ora e mostra la risposta nella Home. Poi invia una segnalazione del problema."),
    "Gets the latest cheats from the GeckoCodes archive. Your own cheats and values stay.": (
        "Obtiene los trucos más recientes del archivo de GeckoCodes. Tus propios trucos y valores se mantienen.",
        "GeckoCodesのアーカイブから最新のチートを取得します。自分で追加したチートと値はそのままです。",
        "Baixa as trapaças mais recentes do arquivo do GeckoCodes. Suas trapaças e valores continuam.",
        "Prende i trucchi più recenti dall'archivio GeckoCodes. I tuoi trucchi e valori restano."),
    "Getting a USB drive working": (
        "Hacer funcionar una unidad USB",
        "USBドライブを使えるようにする",
        "Fazer uma unidade USB funcionar",
        "Far funzionare un'unità USB"),
    "Help": (
        "Ayuda",
        "ヘルプ",
        "Ajuda",
        "Aiuto"),
    "Home order": (
        "Orden de Inicio",
        "ホームの並び順",
        "Ordem do Início",
        "Ordine della Home"),
    "Home starts on": (
        "Inicio se abre en",
        "ホームの起動時",
        "Início abre em",
        "Home si apre su"),
    "Home starts on: {1}": (
        "Inicio se abre en: {1}",
        "ホームの起動時: {1}",
        "Início abre em: {1}",
        "Home si apre su: {1}"),
    "First page": (
        "Primera página",
        "最初のページ",
        "Primeira página",
        "Prima pagina"),
    "Last game": (
        "Último juego",
        "最後のゲーム",
        "Último jogo",
        "Ultimo gioco"),
    "Its values": (
        "Sus valores",
        "値",
        "Seus valores",
        "I suoi valori"),
    "Its values could not be found in the file.": (
        "No se encontraron sus valores en el archivo.",
        "ファイルに値が見つかりませんでした。",
        "Os valores dela não foram encontrados no arquivo.",
        "I suoi valori non sono stati trovati nel file."),
    "Last played": (
        "Último jugado",
        "最後に遊んだ順",
        "Último jogado",
        "Ultimo giocato"),
    "Most played": (
        "Más jugados",
        "よく遊ぶ順",
        "Mais jogados",
        "Più giocati"),
    "Play": (
        "Jugar",
        "遊ぶ",
        "Jogar",
        "Gioca"),
    "Play history": (
        "Historial de juego",
        "プレイ履歴",
        "Histórico de jogo",
        "Cronologia di gioco"),
    "Scan the code for the guide.": (
        "Escanea el código para ver la guía.",
        "コードを読み取るとガイドが見られます。",
        "Escaneie o código para ver o guia.",
        "Inquadra il codice per la guida."),
    "Set values": (
        "Elegir valores",
        "値を設定",
        "Definir valores",
        "Imposta i valori"),
    "Test switches are on": (
        "Hay ajustes de prueba activos",
        "テスト用の設定がオンです",
        "Há opções de teste ligadas",
        "Ci sono opzioni di prova attive"),
    "Test switches cleared: games start with all of RiftWii's fixes again.": (
        "Ajustes de prueba quitados: los juegos vuelven a iniciarse con todas las correcciones de RiftWii.",
        "テスト用の設定を外しました: ゲームはまたRiftWiiのすべての修正つきで起動します。",
        "Opções de teste removidas: os jogos voltam a iniciar com todas as correções do RiftWii.",
        "Opzioni di prova tolte: i giochi si avviano di nuovo con tutte le correzioni di RiftWii."),
    "The cheat has no notes about its values: its author's page may say what they are.": (
        "El truco no tiene notas sobre sus valores: la página de su autor puede decir cuáles son.",
        "このチートには値についての説明がありません。作者のページに書いてあるかもしれません。",
        "A trapaça não tem notas sobre seus valores: a página do autor pode dizer quais são.",
        "Il trucco non ha note sui suoi valori: la pagina del suo autore potrebbe dire quali sono."),
    "The menu restarts to show it when you leave Settings.": (
        "El menú se reinicia para mostrarlo al salir de Ajustes.",
        "設定を出るとメニューが再起動して反映されます。",
        "O menu reinicia para mostrá-lo quando você sair das Configurações.",
        "Il menu si riavvia per mostrarlo quando esci dalle Impostazioni."),
    "Your order": ("Tu orden", "自分の並び順", "Sua ordem", "Il tuo ordine"),
    "Let go of A: put it down   At a side: turn the page": (
        "Suelta A: dejarlo   En un lado: pasar página",
        "Aを離す: 置く   端で止める: ページをめくる",
        "Solte A: deixar   Num lado: mudar de página",
        "Rilascia A: posa   Su un lato: cambia pagina"),
    "D-pad: move   A: put it down   B: put it back": (
        "Cruceta: mover   A: dejarlo   B: devolverlo",
        "十字ボタン: 動かす   A: 置く   B: 元に戻す",
        "Direcional: mover   A: deixar   B: devolver",
        "Croce: sposta   A: posa   B: rimetti a posto"),
    "1: view   2: settings   -/+: pages   B+A: move": (
        "1: vista   2: ajustes   -/+: páginas   B+A: mover",
        "1: 表示   2: 設定   -/+: ページ   B+A: 動かす",
        "1: visão   2: configurações   -/+: páginas   B+A: mover",
        "1: vista   2: impostazioni   -/+: pagine   B+A: sposta"),
    "1: view  2: settings  B: A-Z  B+A: move": (
        "1: vista  2: ajustes  B: A-Z  B+A: mover",
        "1: 表示  2: 設定  B: A〜Z  B+A: 動かす",
        "1: visão  2: config.  B: A-Z  B+A: mover",
        "1: vista  2: impost.  B: A-Z  B+A: sposta"),
    "1: view   2: settings   -/+: pages": (
        "1: vista   2: ajustes   -/+: páginas",
        "1: 表示   2: 設定   -/+: ページ",
        "1: visão   2: configurações   -/+: páginas",
        "1: vista   2: impostazioni   -/+: pagine"),
    "The values were not saved: {1}": (
        "Los valores no se guardaron: {1}",
        "値は保存されませんでした: {1}",
        "Os valores não foram salvos: {1}",
        "I valori non sono stati salvati: {1}"),
    "This cheat has values to fill in (the X's): press A to set them.": (
        "Este truco tiene valores por rellenar (las X): pulsa A para elegirlos.",
        "このチートには入れる値があります (Xの部分)。Aを押して設定してください。",
        "Esta trapaça tem valores a preencher (os X): aperte A para defini-los.",
        "Questo trucco ha valori da inserire (le X): premi A per impostarli."),
    "This is the font on screen now.": (
        "Esta es la fuente que se ve ahora.",
        "今表示されているフォントです。",
        "Esta é a fonte na tela agora.",
        "Questo è il carattere sullo schermo ora."),
    "This is the theme on screen now.": (
        "Este es el tema que se ve ahora.",
        "今表示されているテーマです。",
        "Este é o tema na tela agora.",
        "Questo è il tema sullo schermo ora."),
    "USB drive help": (
        "Ayuda con la unidad USB",
        "USBドライブのヘルプ",
        "Ajuda com a unidade USB",
        "Aiuto per l'unità USB"),
    "Values of {1}: {2}. Press A to change them.": (
        "Valores de {1}: {2}. Pulsa A para cambiarlos.",
        "{1}の値: {2}。Aを押すと変更できます。",
        "Valores de {1}: {2}. Aperte A para mudá-los.",
        "Valori di {1}: {2}. Premi A per cambiarli."),
    "What's new": (
        "Novedades",
        "新しくなったこと",
        "Novidades",
        "Novità"),
    "What's new in RiftWii {1}": (
        "Novedades de RiftWii {1}",
        "RiftWii {1}の新しくなったこと",
        "Novidades do RiftWii {1}",
        "Novità di RiftWii {1}"),
    "Which USB port is the adapter plugged into?": (
        "¿En qué puerto USB está conectado el adaptador?",
        "アダプターはどのUSBポートにつないでいますか?",
        "Em qual porta USB o adaptador está ligado?",
        "In quale porta USB è collegato l'adattatore?"),
    "Which port?": (
        "¿Qué puerto?",
        "どのポート?",
        "Qual porta?",
        "Quale porta?"),
    "USB controllers": ("Mandos USB", "USBコントローラー", "Controles USB", "Controller USB"),
    "USB controllers: working": ("Mandos USB: funcionando", "USBコントローラー: 動作中", "Controles USB: funcionando", "Controller USB: funzionanti"),
    "USB input devices": (
        "Dispositivos de entrada USB",
        "USB入力機器",
        "Dispositivos de entrada USB",
        "Dispositivi di ingresso USB"),
    "Wii Remote rumble": (
        "Vibración del Wii Remote",
        "Wiiリモコンの振動",
        "Vibração do Wii Remote",
        "Vibrazione del Wii Remote"),
    "{1}: {2} ({3} digits)": (
        "{1}: {2} ({3} dígitos)",
        "{1}: {2} ({3}桁)",
        "{1}: {2} ({3} dígitos)",
        "{1}: {2} ({3} cifre)"),
    "{1}: {2}. It is on.": (
        "{1}: {2}. Está activado.",
        "{1}: {2}。オンになっています。",
        "{1}: {2}. Está ligado.",
        "{1}: {2}. È attivo."),
    "Your cIOS is out of date": ("Tu cIOS está desactualizado", "cIOSが古くなっています", "Seu cIOS está desatualizado", "Il tuo cIOS non è aggiornato"),
    "IOS{1} is {2}. You're on an out-of-date cIOS, and this makes it harder to find out which bugs are causing what, so please update to the latest cIOS (d2x v11 beta3). Follow this guide: {3}": ("IOS{1} es {2}. Usas un cIOS desactualizado, y eso hace más difícil saber qué causa cada error, así que actualiza al cIOS más reciente (d2x v11 beta3). Sigue esta guía: {3}", "IOS{1}は{2}です。古いcIOSでは、どの不具合が何によって起きているのか調べにくくなります。最新のcIOS (d2x v11 beta3) に更新してください。手順はこのガイドを見てください: {3}", "IOS{1} é {2}. Você está num cIOS desatualizado, o que dificulta descobrir a causa de cada erro; atualize para o cIOS mais recente (d2x v11 beta3). Siga este guia: {3}", "IOS{1} è {2}. Stai usando un cIOS non aggiornato, e questo rende più difficile capire quale bug causa cosa: aggiorna al cIOS più recente (d2x v11 beta3). Segui questa guida: {3}"),
    "No cheat file yet, and the network is not up. Check the Wii's Internet settings, then choose Download.": ("Aún no hay archivo de trucos y la red no está activa. Revisa la configuración de Internet de la Wii y luego elige Descargar.", "チートファイルがまだなく、ネットワークもつながっていません。Wiiのインターネット設定を確認してから「ダウンロード」を選んでください。", "Ainda não há arquivo de trapaças e a rede não está ativa. Verifique as configurações de Internet do Wii e depois escolha Baixar.", "Nessun file di trucchi e la rete non è attiva. Controlla le impostazioni Internet della Wii, poi scegli Scarica."),
    "This cIOS can't start games": ("Este cIOS no puede iniciar juegos", "このcIOSではゲームを起動できません", "Este cIOS não pode iniciar jogos", "Questo cIOS non può avviare giochi"),
    "The build has too many files to make an image of here (out of memory).": (
        "La build tiene demasiados archivos para crear una imagen aquí (sin memoria).",
        "ビルドのファイルが多すぎて、ここではイメージを作れません (メモリ不足)。",
        "A build tem arquivos demais para criar uma imagem aqui (sem memória).",
        "La build ha troppi file per crearne un'immagine qui (memoria esaurita)."),
    # The shelf, the clock and What's new (2610-29x)
    "Turns off the clock on Home.": ("Desactiva el reloj de Inicio.", "ホームの時計をオフにします。", "Desativa o relógio do Início.", "Disattiva l'orologio della Home."),
    "Nothing o'clock. The clock stays.": ("Son las nada en punto. El reloj se queda.", "ナッシング時ちょうど。時計はそのままです。", "Nada em ponto. O relógio fica.", "Sono le niente in punto. L'orologio resta."),
    "USA": ("EE. UU.", "アメリカ", "EUA", "USA"),
    "Europe": ("Europa", "ヨーロッパ", "Europa", "Europa"),
    "Japan": ("Japón", "日本", "Japão", "Giappone"),
    "Korea": ("Corea", "韓国", "Coreia", "Corea"),
    "Taiwan": ("Taiwán", "台湾", "Taiwan", "Taiwan"),
    "Not played yet": ("Sin jugar todavía", "まだ遊んでいません", "Ainda não jogado", "Non ancora giocato"),
    "Played once": ("Jugado una vez", "1回遊びました", "Jogado uma vez", "Giocato una volta"),
    "Played {1} times": ("Jugado {1} veces", "{1}回遊びました", "Jogado {1} vezes", "Giocato {1} volte"),
    "Recent": ("Recientes", "最近", "Recentes", "Recenti"),
    # The channel update RiftWii waits for (channel 11)
    "Update the RiftWii channel": ("Actualiza el canal de RiftWii", "RiftWiiチャンネルを更新してください", "Atualize o canal do RiftWii", "Aggiorna il canale di RiftWii"),
    "Your RiftWii channel on the Wii Menu is version {1}, and this RiftWii needs version {2}: it shows each step while it starts, and an error instead of freezing. RiftWii can't be used until the channel is updated.": ("Tu canal de RiftWii en el Menú de Wii es la versión {1}, y este RiftWii necesita la versión {2}: muestra cada paso al arrancar y un error en vez de congelarse. No se puede usar RiftWii hasta que actualices el canal.", "WiiメニューのRiftWiiチャンネルはバージョン{1}ですが、このRiftWiiにはバージョン{2}が必要です。起動中の各ステップを表示し、止まる代わりにエラーを表示します。チャンネルを更新するまでRiftWiiは使えません。", "O canal do RiftWii no Menu Wii é a versão {1}, e este RiftWii precisa da versão {2}: ela mostra cada passo ao iniciar e um erro em vez de travar. O RiftWii não pode ser usado até o canal ser atualizado.", "Il canale di RiftWii nel Menu Wii è la versione {1}, e questo RiftWii richiede la versione {2}: mostra ogni passaggio all'avvio e un errore invece di bloccarsi. Non puoi usare RiftWii finché il canale non è aggiornato."),
    "The installer opens, then brings you back here.": ("Se abre el instalador y luego vuelves aquí.", "インストーラーが開き、そのあとここに戻ります。", "O instalador abre e depois traz você de volta aqui.", "Si apre l'installer, che poi ti riporta qui."),
    "RiftWii can't update it from here: {1}.": ("RiftWii no puede actualizarlo desde aquí: {1}.", "RiftWiiからは更新できません: {1}。", "O RiftWii não consegue atualizá-lo daqui: {1}.", "RiftWii non può aggiornarlo da qui: {1}."),
    "Update now": ("Actualizar ahora", "今すぐ更新", "Atualizar agora", "Aggiorna ora"),
    "Check again": ("Volver a comprobar", "もう一度確認", "Verificar de novo", "Controlla di nuovo"),
    "Exit RiftWii": ("Salir de RiftWii", "RiftWiiを終了", "Sair do RiftWii", "Esci da RiftWii"),
    "The RiftWii channel needs updating. Its new installer is still downloading; RiftWii asks you to install it at the next start.": ("Hay que actualizar el canal de RiftWii. Su nuevo instalador aún se está descargando; RiftWii te pedirá instalarlo la próxima vez que se inicie.", "RiftWiiチャンネルの更新が必要です。新しいインストーラーはまだダウンロード中です。次に起動したときにインストールを求めます。", "O canal do RiftWii precisa ser atualizado. O novo instalador ainda está sendo baixado; o RiftWii pedirá para instalá-lo na próxima vez que iniciar.", "Il canale di RiftWii va aggiornato. Il nuovo installer è ancora in download; RiftWii ti chiederà di installarlo al prossimo avvio."),
    # What's new in Stable 2610
    # Settings > Reset all settings
    "Reset all settings": ("Restablecer todos los ajustes", "すべての設定をリセット", "Redefinir todas as configurações", "Ripristina tutte le impostazioni"),
    "Reset": ("Restablecer", "リセット", "Redefinir", "Ripristina"),
    "Reset all settings?": ("¿Restablecer todos los ajustes?", "すべての設定をリセットしますか?", "Redefinir todas as configurações?", "Ripristinare tutte le impostazioni?"),
    # Wii channels (WiiWare and Virtual Console)
    "Install WAD files": ("Instalar archivos WAD", "WADファイルをインストール", "Instalar arquivos WAD", "Installa file WAD"),
    "{1} found": ("{1} encontrados", "{1}個", "{1} encontrados", "{1} trovati"),
    "Installs the .wad files in the wad folder of the SD card into the emulated NAND where USB Loader GX keeps its channels, and lists them on Home. The Wii itself is not changed.": ("Instala los archivos .wad de la carpeta wad de la tarjeta SD en la NAND emulada donde USB Loader GX guarda sus canales, y los muestra en Inicio. La propia Wii no cambia.", "SDカードのwadフォルダにある.wadファイルを、USB Loader GXがチャンネルを置くエミュレートNANDにインストールし、ホームに表示します。Wii本体は変わりません。", "Instala os arquivos .wad da pasta wad do cartão SD na NAND emulada onde o USB Loader GX guarda seus canais, e os mostra no Início. O próprio Wii não muda.", "Installa i file .wad della cartella wad della scheda SD nella NAND emulata dove USB Loader GX tiene i suoi canali, e li mostra nella Home. La Wii stessa non cambia."),
    "No .wad files in the wad folder of the SD card.": ("No hay archivos .wad en la carpeta wad de la tarjeta SD.", "SDカードのwadフォルダに.wadファイルがありません。", "Não há arquivos .wad na pasta wad do cartão SD.", "Nessun file .wad nella cartella wad della scheda SD."),
    "Install {1} WAD file(s) into {2}? The Wii itself is not changed.": ("¿Instalar {1} archivo(s) WAD en {2}? La propia Wii no cambia.", "{1}個のWADファイルを{2}にインストールしますか？Wii本体は変わりません。", "Instalar {1} arquivo(s) WAD em {2}? O próprio Wii não muda.", "Installare {1} file WAD in {2}? La Wii stessa non cambia."),
    "Install": ("Instalar", "インストール", "Instalar", "Installa"),
    "Installing WAD files": ("Instalando archivos WAD", "WADファイルをインストール中", "Instalando arquivos WAD", "Installazione dei file WAD"),
    "{1} of {2}: {3}": ("{1} de {2}: {3}", "{2}個中{1}個目: {3}", "{1} de {2}: {3}", "{1} di {2}: {3}"),
    "Installed {1} of {2}. They are on Home now.": ("Instalados {1} de {2}. Ya están en Inicio.", "{2}個中{1}個をインストールしました。ホームに表示されています。", "Instalados {1} de {2}. Já estão no Início.", "Installati {1} di {2}. Ora sono nella Home."),
    "Not installed: {1}. The reasons are in sd:/riftwii/session.log.": ("Sin instalar: {1}. Los motivos están en sd:/riftwii/session.log.", "インストールされなかったもの: {1}。理由はsd:/riftwii/session.logにあります。", "Não instalados: {1}. Os motivos estão em sd:/riftwii/session.log.", "Non installati: {1}. I motivi sono in sd:/riftwii/session.log."),
    "The emulated NAND folder can't be used: {1}": ("No se puede usar la carpeta de la NAND emulada: {1}", "エミュレートNANDのフォルダを使えません: {1}", "A pasta da NAND emulada não pode ser usada: {1}", "La cartella della NAND emulata non si può usare: {1}"),
    "Wii channels": ("Canales Wii", "Wiiチャンネル", "Canais Wii", "Canali Wii"),
    "This game's data was removed from the Wii, so it can't start.": ("Los datos de este juego se borraron de la Wii, así que no puede iniciarse.", "このゲームのデータはWiiから削除されているため、起動できません。", "Os dados deste jogo foram apagados do Wii, então ele não pode ser iniciado.", "I dati di questo gioco sono stati cancellati dalla Wii, quindi non può partire."),
    # What's new in the release after 2611-32
    # Game page: memory for RiftWii's extras
    "Memory for RiftWii's extras": ("Memoria para los extras de RiftWii", "RiftWiiの追加機能が使うメモリ", "Memória para os extras do RiftWii", "Memoria per gli extra di RiftWii"),
    "about {1} KB": ("unos {1} KB", "約{1} KB", "cerca de {1} KB", "circa {1} KB"),
    "(a lot)": ("(mucha)", "(多め)", "(muita)", "(molta)"),
    "RVZ and mods": ("RVZ y mods", "RVZとMOD", "RVZ e mods", "RVZ e mod"),
    "mods": ("mods", "MOD", "mods", "mod"),
    "saves on the card": ("partidas en la tarjeta", "カードへのセーブ", "jogos salvos no cartão", "salvataggi sulla scheda"),
    "SD card for the game": ("tarjeta SD para el juego", "ゲーム用のSDカード", "cartão SD para o jogo", "scheda SD per il gioco"),
    "crash recorder": ("registro de cuelgues", "クラッシュ記録", "registro de travamentos", "registro dei crash"),
    "screenshots": ("capturas", "スクリーンショット", "capturas", "screenshot"),
    "About this game": ("Sobre este juego", "このゲームについて", "Sobre este jogo", "Informazioni sul gioco"),
    "Wii Remote": ("Mando de Wii", "Wiiリモコン", "Wii Remote", "Telecomando Wii"),
    "Nunchuk": ("Nunchuk", "ヌンチャク", "Nunchuk", "Nunchuk"),
    "Wii U Pro Controller": ("Mando Pro de Wii U", "Wii U PROコントローラ", "Controle Pro do Wii U", "Wii U Pro Controller"),
    "Classic Controller": ("Mando Clásico", "クラシックコントローラ", "Classic Controller", "Controller tradizionale"),
    "GameCube controller": ("Mando de GameCube", "ゲームキューブコントローラ", "Controle do GameCube", "Controller GameCube"),
    "Balance Board": ("Wii Balance Board", "バランスWiiボード", "Balance Board", "Balance Board"),
    "Wii MotionPlus": ("Wii MotionPlus", "Wiiモーションプラス", "Wii MotionPlus", "Wii MotionPlus"),
    "Wii Wheel": ("Wii Wheel", "Wiiハンドル", "Wii Wheel", "Wii Wheel"),
    "Wii Zapper": ("Wii Zapper", "Wiiザッパー", "Wii Zapper", "Wii Zapper"),
    "Microphone (Wii Speak)": ("Micrófono (Wii Speak)", "マイク（Wiiスピーク）", "Microfone (Wii Speak)", "Microfono (Wii Speak)"),
    "USB keyboard": ("Teclado USB", "USBキーボード", "Teclado USB", "Tastiera USB"),
    "Nintendo DS": ("Nintendo DS", "ニンテンドーDS", "Nintendo DS", "Nintendo DS"),
    "Guitar": ("Guitarra", "ギター", "Guitarra", "Chitarra"),
    "Drums": ("Batería", "ドラム", "Bateria", "Batteria"),
    "Dance mat": ("Alfombra de baile", "ダンスマット", "Tapete de dança", "Tappetino da ballo"),
    "uDraw tablet": ("Tableta uDraw", "uDrawタブレット", "Mesa digitalizadora uDraw", "Tavoletta uDraw"),
    "January": ("enero", "1月", "janeiro", "gennaio"),
    "February": ("febrero", "2月", "fevereiro", "febbraio"),
    "March": ("marzo", "3月", "março", "marzo"),
    "April": ("abril", "4月", "abril", "aprile"),
    "May": ("mayo", "5月", "maio", "maggio"),
    "June": ("junio", "6月", "junho", "giugno"),
    "July": ("julio", "7月", "julho", "luglio"),
    "August": ("agosto", "8月", "agosto", "agosto"),
    "September": ("septiembre", "9月", "setembro", "settembre"),
    "October": ("octubre", "10月", "outubro", "ottobre"),
    "November": ("noviembre", "11月", "novembro", "novembre"),
    "December": ("diciembre", "12月", "dezembro", "dicembre"),
    "{1} {2}, {3}": ("{2} de {1} de {3}", "{3}年{1}{2}日", "{2} de {1} de {3}", "{2} {1} {3}"),
    "Downloading game details": ("Descargando los datos de los juegos", "ゲーム情報をダウンロード中", "Baixando os dados dos jogos", "Scaricamento dei dati dei giochi"),
    "No game details": ("Sin datos del juego", "ゲーム情報なし", "Sem dados do jogo", "Nessun dato del gioco"),
    "Could not download them: {1}": ("No se pudieron descargar: {1}", "ダウンロードできませんでした：{1}", "Não foi possível baixá-los: {1}", "Impossibile scaricarli: {1}"),
    "Reading game details...": ("Leyendo los datos de los juegos...", "ゲーム情報を読み込み中...", "Lendo os dados dos jogos...", "Lettura dei dati dei giochi..."),
    "Once for all your games: next time they open at once.": ("Una vez para todos tus juegos: la próxima vez se abren al instante.", "すべてのゲームの分を一度だけ読み込みます。次からはすぐに開きます。", "Uma vez para todos os seus jogos: da próxima vez abrem na hora.", "Una volta per tutti i tuoi giochi: la prossima volta si aprono subito."),
    "No details for this game": ("No hay datos de este juego", "このゲームの情報はありません", "Não há dados deste jogo", "Nessun dato per questo gioco"),
    "GameTDB's database does not list {1}.": ("La base de datos de GameTDB no incluye {1}.", "GameTDBのデータベースに{1}はありません。", "A base de dados do GameTDB não inclui {1}.", "Il database di GameTDB non contiene {1}."),
    "Could not read them: {1}": ("No se pudieron leer: {1}", "読み込めませんでした：{1}", "Não foi possível lê-los: {1}", "Impossibile leggerli: {1}"),
    "No game details yet": ("Aún no hay datos de los juegos", "ゲーム情報はまだありません", "Ainda não há dados dos jogos", "Ancora nessun dato dei giochi"),
    "Download game details?": ("¿Descargar los datos de los juegos?", "ゲーム情報をダウンロードしますか？", "Baixar os dados dos jogos?", "Scaricare i dati dei giochi?"),
    "They come from GameTDB's database of every Wii game: about 3 MB, kept on the SD card. Download it now?": ("Vienen de la base de datos de GameTDB con todos los juegos de Wii: unos 3 MB, guardados en la tarjeta SD. ¿Descargarla ahora?", "GameTDBの全Wiiゲームのデータベースから取得します（約3 MB、SDカードに保存）。今すぐダウンロードしますか？", "Vêm da base de dados do GameTDB com todos os jogos de Wii: cerca de 3 MB, guardados no cartão SD. Baixar agora?", "Provengono dal database di GameTDB con tutti i giochi Wii: circa 3 MB, salvati sulla scheda SD. Scaricarlo ora?"),
    "Players": ("Jugadores", "人数", "Jogadores", "Giocatori"),
    "1 player": ("1 jugador", "1人", "1 jogador", "1 giocatore"),
    "1 to {1} players": ("De 1 a {1} jugadores", "1～{1}人", "De 1 a {1} jogadores", "Da 1 a {1} giocatori"),
    "Needed to play": ("Necesario para jugar", "プレイに必要", "Necessário para jogar", "Necessario per giocare"),
    "Also works with": ("También funciona con", "こちらも使えます", "Também funciona com", "Funziona anche con"),
    "Connected": ("Conectado", "接続中", "Conectado", "Collegato"),
    "Not connected": ("Sin conectar", "未接続", "Não conectado", "Non collegato"),
    "Story": ("Historia", "ストーリー", "História", "Trama"),
    "Game details of {1}": ("Datos del {1}", "{1}のゲーム情報", "Dados de {1}", "Dati del {1}"),
    "From GameTDB, the database of Wii games its community keeps.": ("De GameTDB, la base de datos de juegos de Wii que mantiene su comunidad.", "コミュニティが管理するWiiゲームのデータベース、GameTDBより。", "Do GameTDB, a base de dados de jogos de Wii mantida pela comunidade.", "Da GameTDB, il database dei giochi Wii curato dalla sua comunità."),
    "Select": ("Elegir", "決定", "Escolher", "Scegli"),
    "Controllers": ("Mandos", "コントローラー", "Controles", "Controller"),
    "Game settings": ("Ajustes del juego", "ゲームの設定", "Configurações do jogo", "Impostazioni del gioco"),
    "Mods on: {1}": ("Mods activados: {1}", "オンのMOD：{1}", "Mods ativados: {1}", "Mod attive: {1}"),
    "{1} changed": ("{1} cambiados", "{1}個変更", "{1} alterados", "{1} modificati"),
    "About": ("Acerca de", "情報", "Sobre", "Info"),
    "Drives": ("Unidades", "ドライブ", "Unidades", "Unità"),
    "Home": ("Inicio", "ホーム", "Início", "Home"),
    "Options": ("Opciones", "オプション", "Opções", "Opzioni"),
    "Released": ("Salida", "発売日", "Lançamento", "Uscita"),
    "Genre": ("Género", "ジャンル", "Gênero", "Genere"),
    "Made by": ("Hecho por", "制作", "Feito por", "Creato da"),
    "Developer": ("Desarrollador", "開発", "Desenvolvedor", "Sviluppatore"),
    "Publisher": ("Editor", "発売元", "Distribuidora", "Editore"),
    "Up to {1} players": ("Hasta {1} jugadores", "最大{1}人", "Até {1} jogadores", "Fino a {1} giocatori"),
    "Pages at the sides": (
        "Páginas a los lados",
        "左右のページ",
        "Páginas nas laterais",
        "Pagine ai lati"),
    # A game's extra Home tiles, each with its own mods (riftwii/profiles.hpp).
    "Could not save the tiles to the SD card.": (
        "No se pudieron guardar las casillas en la tarjeta SD.",
        "タイルをSDカードに保存できませんでした。",
        "Não foi possível salvar os blocos no cartão SD.",
        "Impossibile salvare i riquadri sulla scheda SD."),
    "The tile needs a name.": (
        "La casilla necesita un nombre.",
        "タイルに名前を付けてください。",
        "O bloco precisa de um nome.",
        "Il riquadro ha bisogno di un nome."),
    "This game has {1} tiles already, as many as it can have.": (
        "Este juego ya tiene {1} casillas, el máximo posible.",
        "このゲームのタイルはすでに{1}個あり、これ以上は作れません。",
        "Este jogo já tem {1} blocos, o máximo possível.",
        "Questo gioco ha già {1} riquadri, il massimo possibile."),
    "Home has {1} extra tiles already, as many as it can have.": (
        "El inicio ya tiene {1} casillas extra, el máximo posible.",
        "ホームの追加タイルはすでに{1}個あり、これ以上は作れません。",
        "O início já tem {1} blocos extras, o máximo possível.",
        "La home ha già {1} riquadri in più, il massimo possibile."),
    "This game has no ID to keep its tile under.": (
        "Este juego no tiene un ID con el que guardar su casilla.",
        "このゲームにはタイルを保存するためのIDがありません。",
        "Este jogo não tem um ID para guardar o bloco.",
        "Questo gioco non ha un ID con cui salvare il riquadro."),
    "Could not save the tile's mods to the SD card.": (
        "No se pudieron guardar los mods de la casilla en la tarjeta SD.",
        "タイルのMODをSDカードに保存できませんでした。",
        "Não foi possível salvar os mods do bloco no cartão SD.",
        "Impossibile salvare le mod del riquadro sulla scheda SD."),
    "This tile is not on the list any more.": (
        "Esta casilla ya no está en la lista.",
        "このタイルはもう一覧にありません。",
        "Este bloco não está mais na lista.",
        "Questo riquadro non è più nell'elenco."),
    "Shift": (
        "Mayús",
        "大文字",
        "Shift",
        "Maiusc"),
    "Make a Home tile with these mods...": (
        "Crear una casilla de inicio con estos mods...",
        "このMODでホームにタイルを作る...",
        "Criar um bloco no início com estes mods...",
        "Crea un riquadro nella home con queste mod..."),
    "Rename this tile...": (
        "Cambiar el nombre de esta casilla...",
        "このタイルの名前を変える...",
        "Renomear este bloco...",
        "Rinomina questo riquadro..."),
    "GameTDB entry": ("Entrada de GameTDB", "GameTDBの項目", "Entrada do GameTDB", "Voce di GameTDB"),
    "Current entry": ("Entrada actual", "今の項目", "Entrada atual", "Voce attuale"),
    "Type an ID": ("Escribir un código", "IDを入力", "Digitar um código", "Inserisci un codice"),
    "Use the tile's name to look for a match.": (
        "Busca una entrada con el nombre de la casilla.",
        "タイルの名前で項目を探します。",
        "Procura uma entrada pelo nome do bloco.",
        "Cerca una voce con il nome del riquadro."),
    "Use the tile's name to look for a match. Now: {1}": (
        "Busca una entrada con el nombre de la casilla. Ahora: {1}",
        "タイルの名前で項目を探します。今: {1}",
        "Procura uma entrada pelo nome do bloco. Agora: {1}",
        "Cerca una voce con il nome del riquadro. Ora: {1}"),
    "Enter six letters or numbers.": (
        "Escribe seis letras o números.",
        "英数字を6文字入力します。",
        "Digite seis letras ou números.",
        "Inserisci sei lettere o numeri."),
    "This ID is not in the GameTDB data on the SD card.": (
        "Este código no está en los datos de GameTDB de la tarjeta SD.",
        "このIDはSDカードのGameTDBデータにありません。",
        "Este código não está nos dados do GameTDB do cartão SD.",
        "Questo codice non è nei dati di GameTDB sulla scheda SD."),
    "Remove this tile from Home": (
        "Quitar esta casilla del inicio",
        "このタイルをホームから消す",
        "Remover este bloco do início",
        "Togli questo riquadro dalla home"),
    "Puts this game on Home again as a tile of its own, which starts it with the mods and settings set here.": (
        "Pone este juego otra vez en el inicio como una casilla propia, que lo inicia con los mods y ajustes elegidos aquí.",
        "このゲームを専用のタイルとしてもう一つホームに置きます。そのタイルからは、ここで選んだMODと設定で起動します。",
        "Coloca este jogo de novo no início como um bloco próprio, que o inicia com os mods e configurações escolhidos aqui.",
        "Mette di nuovo questo gioco nella home come riquadro a sé, che lo avvia con le mod e le impostazioni scelte qui."),
    "This page is the \"{1}\" tile's: what is changed here is changed for it only.": (
        "Esta página es la de la casilla \"{1}\": lo que cambies aquí cambia solo para ella.",
        "このページは「{1}」タイルのものです。ここでの変更はこのタイルだけに反映されます。",
        "Esta página é a do bloco \"{1}\": o que mudar aqui muda só para ele.",
        "Questa pagina è del riquadro \"{1}\": ciò che cambi qui cambia solo per lui."),
    "Takes the \"{1}\" tile off Home. The game and its mods stay.": (
        "Quita la casilla \"{1}\" del inicio. El juego y sus mods se quedan.",
        "「{1}」タイルをホームから消します。ゲームとMODは残ります。",
        "Tira o bloco \"{1}\" do início. O jogo e os mods continuam.",
        "Toglie il riquadro \"{1}\" dalla home. Il gioco e le sue mod restano."),
    "Rename the tile": (
        "Cambiar el nombre de la casilla",
        "タイルの名前を変える",
        "Renomear o bloco",
        "Rinomina il riquadro"),
    "Name the new tile": (
        "Nombre de la nueva casilla",
        "新しいタイルの名前",
        "Nome do novo bloco",
        "Nome del nuovo riquadro"),
    "Renamed \"{1}\".": (
        "Nuevo nombre: \"{1}\".",
        "名前を「{1}」に変えました。",
        "Novo nome: \"{1}\".",
        "Nuovo nome: \"{1}\"."),
    "\"{1}\" is on Home now: its tile starts the game with these mods. Its own picture can go in sd:/riftwii/profiles/{2}.png.": (
        "\"{1}\" ya está en el inicio: su casilla inicia el juego con estos mods. Puedes ponerle una imagen propia en sd:/riftwii/profiles/{2}.png.",
        "「{1}」をホームに置きました。このタイルからはこのMODでゲームが起動します。専用の画像は sd:/riftwii/profiles/{2}.png に置けます。",
        "\"{1}\" já está no início: o bloco inicia o jogo com estes mods. Uma imagem própria pode ir em sd:/riftwii/profiles/{2}.png.",
        "\"{1}\" ora è nella home: il suo riquadro avvia il gioco con queste mod. Un'immagine sua può andare in sd:/riftwii/profiles/{2}.png."),
    "Remove this tile?": (
        "¿Quitar esta casilla?",
        "このタイルを消しますか？",
        "Remover este bloco?",
        "Togliere questo riquadro?"),
    "\"{1}\" goes from Home, with its own mods and settings, and its picture in sd:/riftwii/profiles if it has one. The game and its mods stay.": (
        "\"{1}\" se quita del inicio, con sus propios mods y ajustes, y su imagen de sd:/riftwii/profiles si la tiene. El juego y sus mods se quedan.",
        "「{1}」は専用のMODと設定、それにsd:/riftwii/profilesの画像（あれば）ごとホームから消えます。ゲームとMODは残ります。",
        "\"{1}\" sai do início, com seus próprios mods e configurações, e a imagem dele em sd:/riftwii/profiles, se tiver. O jogo e os mods continuam.",
        "\"{1}\" sparisce dalla home, con le sue mod e impostazioni e la sua immagine in sd:/riftwii/profiles, se ce l'ha. Il gioco e le sue mod restano."),
    "Removed \"{1}\". This page is the game's own again.": (
        "Se quitó \"{1}\". Esta página vuelve a ser la del juego.",
        "「{1}」を消しました。このページはゲーム本来のものに戻りました。",
        "\"{1}\" removido. Esta página voltou a ser a do jogo.",
        "\"{1}\" tolto. Questa pagina è di nuovo quella del gioco."),
    # Plugins (wii/core/plugins.cpp): a part of RiftWii that could not be loaded.
    "The game did not start: {1}": (
        "El juego no se inició: {1}",
        "ゲームが起動しませんでした: {1}",
        "O jogo não iniciou: {1}",
        "Il gioco non si è avviato: {1}"),
    "A part of RiftWii is missing (the {1} add-on). Update RiftWii again.": (
        "Falta una parte de RiftWii (el complemento {1}). Vuelve a actualizar RiftWii.",
        "RiftWiiの一部（{1}アドオン）がありません。もう一度RiftWiiを更新してください。",
        "Falta uma parte do RiftWii (o complemento {1}). Atualize o RiftWii de novo.",
        "Manca una parte di RiftWii (il componente aggiuntivo {1}). Aggiorna di nuovo RiftWii."),
    "A part of RiftWii is damaged (the {1} add-on). Update RiftWii again.": (
        "Una parte de RiftWii está dañada (el complemento {1}). Vuelve a actualizar RiftWii.",
        "RiftWiiの一部（{1}アドオン）が壊れています。もう一度RiftWiiを更新してください。",
        "Uma parte do RiftWii está danificada (o complemento {1}). Atualize o RiftWii de novo.",
        "Una parte di RiftWii è danneggiata (il componente aggiuntivo {1}). Aggiorna di nuovo RiftWii."),
    "A part of RiftWii couldn't be used (the {1} add-on). Update RiftWii again.": (
        "No se pudo usar una parte de RiftWii (el complemento {1}). Vuelve a actualizar RiftWii.",
        "RiftWiiの一部（{1}アドオン）が使えませんでした。もう一度RiftWiiを更新してください。",
        "Não foi possível usar uma parte do RiftWii (o complemento {1}). Atualize o RiftWii de novo.",
        "Non è stato possibile usare una parte di RiftWii (il componente aggiuntivo {1}). Aggiorna di nuovo RiftWii."),
    "The {1} add-on is from a different RiftWii ({2}, this one is {3}). Update RiftWii again.": (
        "El complemento {1} es de otro RiftWii ({2}; este es {3}). Vuelve a actualizar RiftWii.",
        "{1}アドオンは別のRiftWiiのものです（{2}、このRiftWiiは{3}）。もう一度RiftWiiを更新してください。",
        "O complemento {1} é de outro RiftWii ({2}; este é {3}). Atualize o RiftWii de novo.",
        "Il componente aggiuntivo {1} è di un altro RiftWii ({2}, questo è {3}). Aggiorna di nuovo RiftWii."),
    "There was not enough memory for the {1} add-on. Restart RiftWii and try again.": (
        "No había memoria suficiente para el complemento {1}. Reinicia RiftWii y vuelve a intentarlo.",
        "{1}アドオンのためのメモリが足りませんでした。RiftWiiを再起動して、もう一度試してください。",
        "Não havia memória suficiente para o complemento {1}. Reinicie o RiftWii e tente de novo.",
        "Non c'era abbastanza memoria per il componente aggiuntivo {1}. Riavvia RiftWii e riprova."),
    "The {1} add-on did not start. Send a problem report so this can be fixed.": (
        "El complemento {1} no se inició. Envía un informe de problemas para que se pueda arreglar.",
        "{1}アドオンが起動しませんでした。直せるように、問題レポートを送ってください。",
        "O complemento {1} não iniciou. Envie um relatório de problema para que isso seja corrigido.",
        "Il componente aggiuntivo {1} non si è avviato. Invia una segnalazione così si può correggere."),
    "Sharper picture": (
        "Imagen más nítida",
        "くっきりした画面",
        "Imagem mais nítida",
        "Immagine più nitida"),
    "Off (as made)": (
        "No (como se hizo)",
        "オフ (元のまま)",
        "Não (como foi feito)",
        "No (come fatto)"),
    "Turns off the soft blur some games add.": (
        "Quita el ligero desenfoque que añaden algunos juegos.",
        "一部のゲームが加えるぼかしをなくします。",
        "Tira o leve desfoque que alguns jogos colocam.",
        "Toglie la leggera sfocatura che alcuni giochi aggiungono."),
    "Game speed": (
        "Velocidad del juego",
        "ゲームの速さ",
        "Velocidade do jogo",
        "Velocità del gioco"),
    "Smoother (60 Hz)": (
        "Más fluido (60 Hz)",
        "なめらか (60 Hz)",
        "Mais suave (60 Hz)",
        "Più fluido (60 Hz)"),
    "As made (50 Hz)": (
        "Como se hizo (50 Hz)",
        "元のまま (50 Hz)",
        "Como foi feito (50 Hz)",
        "Come fatto (50 Hz)"),
    "There is not enough memory to copy this card. Nothing was copied.": (
        "No hay suficiente memoria para copiar esta tarjeta. No se ha copiado nada.",
        "このカードをコピーするメモリが足りません。何もコピーしていません。",
        "Não há memória suficiente para copiar este cartão. Nada foi copiado.",
        "Memoria insufficiente per copiare questa scheda. Non è stato copiato nulla.",
    ),
}


# Korean, a table of its own (msgid: text), from DDinghoya's translation
# (pull request 20). A msgid missing here shows in English.
KO = {
    "This GameCube file changed or cannot be read. Use Settings > Drives > Look for games again.":
        "게임큐브 파일이 변경되었거나 읽을 수 없습니다. 설정 > 드라이브 > 다시 게임을 찾아보기를 선택하세요.",
    "Player numbers": "플레이어 번호",
    "Player {1}": "플레이어 {1}",
    "Assign": "지정",
    "Wii Remote + Classic Controller": "Wii 리모컨 + 클래식 컨트롤러",
    "Player numbers need registered controllers. Pair them with SYNC first.": "플레이어 번호를 지정하려면 등록된 컨트롤러가 필요합니다. 먼저 SYNC로 연결하세요.",
    "Choose Assign, then press a controller button.": "지정을 선택한 다음 컨트롤러의 버튼을 누르세요.",
    "Wii games use these numbers. The menu keeps its current numbers.": "Wii 게임에서는 이 번호를 사용합니다. 메뉴의 번호는 유지됩니다.",
    "Pair this controller with SYNC first.": "먼저 이 컨트롤러를 SYNC로 연결하세요.",
    "Press any button on the controller for Player {1}.": "플레이어 {1}로 지정할 컨트롤러의 버튼을 누르세요.",
    "Layout": "배치",
    "Choose": "선택",
    "Y: view  Z: settings  L/R: pages": "Y: 보기  Z: 설정  L/R: 페이지",
    "All games":
        "모든 게임",
    "Recently played":
        "최근 플레이",
    "No game on these drives was played from RiftWii yet. Press 1 for all games.":
        "이 드라이브에 있는 게임 중 RiftWii를 통해 실행된 게임은 아직 없습니다. 모든 게임을 보려면 1번을 누르세요.",
    "{1}/{2}":
        "{1}/{2}",
    "Played once, on {1}":
        "{1}에 1회 플레이",
    "Played {1} times, last on {2}":
        "{1} 회 플레이, {2} 마지막 플레이",
    "1: view   2: settings   -/+: pages   B: A to Z":
        "1: 보기   2: 설정   -/+: 페이지   B: A〜Z",
    "Page {1} of {2}":
        "{1} / {2} 페이지",
    "{1}: no games in /wbfs or /games":
        "{1}: /wbfs 또는 /games 폴더에 게임이 없음",
    "SD: no card":
        "SD: 카드 없음",
    "No d2x cIOS in 249-251: games cannot boot yet":
        "슬롯 249~251에 d2x cIOS가 설치되어 있지 않음: 아직 게임을 실행할 수 없음",
    "No games found (usb:/wbfs, usb:/games, sd:/wbfs, sd:/games)":
        "게임을 찾을 수 없음 (usb:/wbfs, usb:/games, sd:/wbfs, sd:/games)",
    "No games found (usb:/wbfs, usb:/games)":
        "게임을 찾을 수 없음 (usb:/wbfs, usb:/games)",
    "No games found (sd:/wbfs, sd:/games)":
        "게임을 찾을 수 없음 (sd:/wbfs, sd:/games)",
    "No games found":
        "게임을 찾을 수 없음",
    "Reading the SD card...":
        "SD 카드 읽는 중...",
    "Reading the USB drive... (a big drive takes a moment)":
        "USB 드라이브를 읽는 중... (용량이 큰 드라이브는 시간이 다소 걸릴 수 있음)",
    "{1} opens once RiftWii has finished reading the drives.":
        "RiftWii가 드라이브를 다 읽으면 {1}이(가) 열립니다.",
    "{1} opens once RiftWii has finished reading the SD card.":
        "RiftWii가 SD 카드를 다 읽으면 {1}이(가) 열립니다.",
    "Mod settings open after the scan. Play checks for mods and skips the rest of the game list.":
        "검색이 끝나면 모드 설정이 열립니다. 플레이를 누르면 모드를 확인하고 나머지 게임 목록 읽기를 건너뜁니다.",
    "Checking for mods before play...":
        "플레이 전에 모드를 확인하는 중...",
    "RiftWii is still reading the drives.":
        "RiftWii가 아직 드라이브를 읽는 중입니다.",
    "Go back to Home and open this again once your games are shown.":
        "홈으로 돌아가 게임이 표시되면 다시 여세요.",
    "Waiting for RiftWii to finish reading the drives...":
        "RiftWii가 드라이브를 다 읽기를 기다리는 중...",
    "Reading the disc...":
        "디스크 읽는 중...",
    "scan failed":
        "스캔 실패",
    "(the menu runs under IOS {1}; USB drives need a base-58 cIOS for that, or set the menu IOS back to 58)":
        "(메뉴는 iOS {1}에서 실행됩니다. USB 드라이브를 사용하려면 base-58 cIOS가 필요하거나, 메뉴 iOS를 58로 다시 설정해야 합니다.)",
    "(after the failed launch RiftWii came back under IOS {1}, which cannot read the drive here; start RiftWii again from the Homebrew Channel)":
        "(출시 실패 후 RiftWii가 드라이브를 인식할 수 없는 IOS {1} 상태로 돌아갔습니다. 홈브류 채널l에서 RiftWii를 다시 실행하세요.)",
    "No disc in the drive":
        "드라이브에 디스크 없음",
    "Disc drive":
        "디스크 드라이브",
    "USB drive":
        "USB 드라이브",
    "SD card":
        "SD 카드",
    "Sun":
        "일",
    "Mon":
        "월",
    "Tue":
        "화",
    "Wed":
        "수",
    "Thu":
        "목",
    "Fri":
        "금",
    "Sat":
        "토",
    "{1}:{2} AM":
        "오전 {1}:{2}",
    "{1}:{2} PM":
        "오후 {1}:{2}",
    "{1} {2}/{3}":
        "{2}/{3} ({1})",
    "MODS":
        "MOD",
    "Back":
        "뒤로",
    "Start":
        "시작",
    "Saves":
        "저장",
    "On the Wii":
        "Wii 본체",
    "SD, from Wii save":
        "SD, Wii 세이브에서",
    "SD, fresh start":
        "SD, 처음부터",
    "SD, emulated NAND":
        "SD, 에뮬레이트 NAND",
    "Kept by the pack":
        "팩이 관리",
    "This pack keeps its own saves. Turn it off to choose here.":
        "이 팩은 자체 세이브 데이터를 사용합니다. 여기서 선택하려면 이 기능을 끄세요.",
    "Saves go to the SD card, starting from the Wii's save.":
        "세이브 데이터는 Wii의 세이브 데이터를 시작으로 SD 카드로 저장됩니다.",
    "Saves go to the SD card, starting fresh.":
        "저장 데이터는 SD 카드에 저장되며, 처음부터 새로 시작하게 됩니다.",
    "Saves go to {1}, shared with other loaders.":
        "세이브 데이터는 {1}에 저장되며, 다른 로더와 공유됩니다.",
    "{1} can't hold saves: use a short folder on the SD card or the USB drive.":
        "{1}에는 저장할 수 없습니다. SD 카드나 USB 드라이브의 짧은 폴더를 사용하세요.",
    "Saves stay on the Wii, as usual.":
        "세이브는 평소와 마찬가지로 Wii 본체에 저장됩니다.",
    "Broken":
        "오류",
    "On":
        "켬",
    "Off":
        "끔",
    "Mods":
        "MOD",
    "None":
        "없음",
    "{1} switched on":
        "{1} 개 켬",
    "On: {1}":
        "켬: {1}",
    "No mods for this game.":
        "이 게임에는 MOD가 없습니다.",
    "1 mod pack for this game. Press A to turn it on.":
        "이 게임용 MOD 팩이 1개 있습니다. A를 눌러 활성화하세요.",
    "{1} mod packs for this game. Press A to turn them on.":
        "{1} 이 게임용 MOD 팩입니다. A를 눌러 활성화하세요.",
    "No mods on the SD card":
        "SD 카드에 MOD 없음",
    "No mods for this game":
        "이 게임에는 모드가 없음",
    "1 XML file is for another game":
        "1 XML 파일은 다른 게임용",
    "{1} XML files are for other games":
        "{1} XML 파일은 다른 게임용",
    "Package scan failed; go back and try again":
        "패키지 검색에 실패했습니다. 이전 단계로 돌아가 다시 시도하기",
    "This XML cannot be read; the error is listed under it.":
        "이 XML을 읽을 수 없습니다. 오류는 그 아래에 나열되어 있습니다.",
    "This XML cannot be read; fix it on the card and come back.":
        "이 XML을 읽을 수 없습니다. 카드에서 수정 후 다시 시도해 주세요.",
    "This pack cannot be turned on.":
        "이 팩은 켤 수 없습니다.",
    "Off. A turns it on.":
        "끔. A를 누르면 켜집니다.",
    "Off. A turns it on and shows its setting.":
        "끔. A가 전원을 켜고 설정을 보여줍니다.",
    "Off. A turns it on and shows its {1} settings.":
        "끔. A가 전원을 켜고 {1} 설정을 표시합니다.",
    "On. It applies as a whole.":
        "켬, 전체적으로 적용됩니다.",
    "On, but nothing chosen yet: pick its settings below.":
        "켬, 하지만 아직 설정이 선택되지 않았습니다. 아래에서 설정을 선택하세요.",
    "On, {1} of {2} settings chosen.":
        "켬, {2}개 설정 중 {1}개 선택됩니다.",
    "No game is selected; go back and pick one.":
        "선택된 게임이 없습니다; 돌아가서 게임을 선택하세요.",
    "Preparing the mods...":
        "MOD 준비 중...",
    "Cheats":
        "치트",
    "Picture width":
        "사진 너비",
    "Deflicker":
        "디플리커",
    "Black borders":
        "검은 테두리",
    "Region video fix":
        "지역 비디오 수정",
    "Framebuffer":
        "프레임버퍼",
    "704 pixels":
        "704 픽셀",
    "720 pixels (full)":
        "720 픽셀 (전체)",
    "Game's own":
        "게임 자체",
    "Off (sharp)":
        "끔 (선명함)",
    "Low":
        "낮음",
    "Medium":
        "중간",
    "High":
        "높음",
    "Remove":
        "제거",
    "Keep":
        "유지하기",
    "Remove all (experimental)":
        "모두 제거 (실험적)",
    "Remove all":
        "모두 제거",
    "Default ({1})":
        "기본 ({1})",
    "On, none picked":
        "켬, 선택된 항목 없음",
    "On, {1} picked":
        "켬, {1} 개 선택됨",
    "Remove stretches the picture over the bars at the sides. Remove all also stretches it over the bars at the top and bottom: experimental, some games show a broken picture or crash with it.":
        "'제거'는 사진을 좌우 여백(바)까지 확장합니다. '모두 제거'은 상하 여백까지 포함해 사진을 확장하는데, 이는 실험적인 기능이므로 일부 게임에서는 화면이 깨지거나 충돌이 발생할 수 있습니다.",
    "Last time, this game left black borders on all sides.":
        "지난번에 이 게임을 했을 때는 사방에 검은 테두리가 생겼습니다.",
    "Last time, this game left black borders at the sides.":
        "지난번에 이 게임을 했을 때는 양옆에 검은 테두리가 생겼습니다.",
    "Last time, this game left black borders at the top and bottom.":
        "지난번에 이 게임은 위아래에 검은색 테두리가 생겼습니다.",
    "Last time, this game filled the whole screen.":
        "지난번에는 이 게임이 화면 전체를 가득 채웠습니다.",
    "Use cheats":
        "치트 사용",
    "Get the latest cheats":
        "최신 치트 정보 확인",
    "Download cheats":
        "치트 다운로드",
    "Download":
        "다운로드",
    "Edit first":
        "먼저 편집",
    "The cheats are in {1}. Edit it on a computer to add your own.":
        "치트가 {1}에 있습니다. 컴퓨터에서 편집하여 직접 추가할 수 있습니다.",
    "Downloading cheats...":
        "치트 다운로드...",
    "{1} cheats. Turn on the ones you want.":
        "{1} 치트입니다. 원하는 항목을 켜세요.",
    "Cheats from GameHacking.org":
        "GameHacking.org의 치트",
    "{1} cheats from GameHacking.org, as the RiiConnect24 archive had none or could not be reached. Turn on the ones you want.":
        "RiiConnect24 아카이브에 없거나 사용할 수 없어서 GameHacking.org에서 치트 {1}개를 받았습니다. 원하는 항목을 켜세요.",
    "Could not download cheats: {1}":
        "치트를 다운로드할 수 없음: {1}",
    "No cheats found online for this game.":
        "이 게임에 대한 치트 정보는 온라인에서 찾을 수 없습니다.",
    "Cheats are only applied when this is On.":
        "이 기능이 켜져 있을 때만 치트가 적용됩니다.",
    "No game is selected.":
        "선택된 게임이 없습니다.",
    "No cheat file yet. Choose Download to get one.":
        "아직 치트 파일이 없습니다. 다운로드를 선택하여 파일을 받으세요.",
    "No cheat file at {1}":
        "{1}에 치트 파일이 없",
    "The cheat file has no cheats in it: {1}":
        "치트 파일에 치트 없음: {1}",
    "The cheat file only has cheats for other versions of this game.":
        "치트 파일에는 이 게임의 다른 버전용 치트만 있습니다.",
    "Settings":
        "설정",
    "Language":
        "언어",
    "Wii: {1}":
        "Wii: {1}",
    "Download missing covers":
        "없는 커버 다운로드",
    "Missing covers will be downloaded when you go back to Home.":
        "홈으로 돌아가면 없는 커버를 다운로드합니다.",
    "Download all 3D covers":
        "모든 3D 커버 다운로드",
    "Downloads a 3D cover for every game.":
        "모든 게임의 3D 커버를 다운로드합니다.",
    "3D covers for every game will be downloaded when you go back to Home.":
        "홈으로 돌아가면 모든 게임의 3D 커버를 다운로드합니다.",
    "Getting 3D covers: {1} of {2}":
        "3D 커버 받는 중: {1}/{2}",
    "3D covers are downloaded for every game GameTDB has one for.":
        "GameTDB에 있는 모든 게임의 3D 커버를 다운로드했습니다.",
    "3D covers stopped: the SD card could not save one. Check that it has free space.":
        "3D 커버를 멈췄습니다: SD 카드에 저장할 수 없었습니다. 남은 공간을 확인하세요.",
    "{1} 3D covers downloaded; {2} got no answer. Press Download all 3D covers again later.":
        "3D 커버 {1}개를 다운로드했습니다. {2}개는 응답이 없었습니다. 나중에 모든 3D 커버 다운로드를 다시 누르세요.",
    "Update":
        "업데이트",
    "Menu IOS":
        "메뉴 IOS",
    "Menu IOS: IOS 58 (no d2x cIOS found)":
        "메뉴 IOS: IOS 58 (d2x cIOS를 찾을 수 없음)",
    "Find network packs (RiiFS)":
        "네트워크 팩 (RiiFS) 찾기",
    "Copy network packs again":
        "네트워크 팩을 다시 복사",
    "Resync":
        "재동기화",
    "Look for games again":
        "다시 게임을 찾아보기",
    "Rescan":
        "재검색",
    "Exit":
        "나가기",
    "Game names follow the language when they are downloaded.":
        "게임 이름은 다운로드 시 해당 언어를 따릅니다.",
    "Downloading game names...":
        "게임 이름 다운로드 중...",
    "Game names updated.":
        "게임 이름이 업데이트되었습니다.",
    "Could not download game names: {1}":
        "게임 이름을 다운로드할 수 없음: {1}",
    "Cannot write sd:/riftwii/settings.txt":
        "sd:/riftwii/settings.txt 파일을 기록할 수 없음",
    "Cannot write sd:/riftwii/menu_ios.txt":
        "sd:/riftwii/menu_ios.txt 파일을 기록할 수 없음",
    "The menu runs under the Homebrew Channel's IOS (the default).":
        "메뉴는 홈브류 채널의 IOS (기본값)에서 실행됩니다.",
    "The menu and every game run under cIOS {1}, so a cIOS with fakemote makes USB DS3/DS4 pads work as Wii Remotes. USB drives in the menu need a base-58 cIOS.":
        "메뉴와 모든 게임은 cIOS {1} 환경에서 구동되므로, 'fakemote' 기능이 포함된 cIOS를 사용하면 USB로 연결된 DS3/DS4 패드를 Wii 리모컨처럼 사용할 수 있습니다. 메뉴에서 USB 드라이브를 사용하려면 base-58 cIOS가 필요합니다.",
    "Takes effect the next time RiftWii starts.":
        "다음에 RiftWii가 시작될 때 적용됩니다.",
    "Starting":
        "시작중",
    "Dumping files from":
        "파일 덤프하기",
    "The game takes over the screen when it is ready.":
        "게임이 준비되면 화면을 가득 채웁니다.",
    "Opening the game...":
        "게임을 시작하는 중...",
    "GameCube adapter":
        "게임큐브 어댑터",
    "Test":
        "테스트",
    "Welcome to RiftWii":
        "RiftWii에 오신 것을 환영합니다",
    "RiftWii starts your Wii games with Riivolution-format mods, from the disc, a USB drive or the SD card. Your game files are never changed. This short tour shows the basics.":
        "RiftWii는 디스크, USB 드라이브 또는 SD 카드에 있는 Wii 게임을 Riivolution 형식의 MOD와 함께 실행해 줍니다. 이때 원본 게임 파일은 전혀 변경되지 않습니다. 이 짧은 소개를 통해 기본적인 사용법을 확인해 보세요.",
    "Your games":
        "게임",
    "Put games in the wbfs or games folder at the top of the SD card or the USB drive (WBFS, ISO or RVZ). A disc in the drive shows up too. Home lists games that have mods first: press 1, or the round button at the bottom left, to see all your games.":
        "SD 카드나 USB 드라이브의 최상위 경로에 있는 `wbfs` 또는 `games` 폴더에 게임 파일(WBFS, ISO 또는 RVZ 형식)을 넣으세요. 드라이브에 삽입된 디스크도 함께 표시됩니다. 홈 화면에는 모드가 적용된 게임이 우선적으로 표시되지만, '1'번 버튼 (또는 왼쪽 하단의 원형 버튼)을 누르면 전체 게임 목록을 확인할 수 있습니다.",
    "Buttons":
        "버튼",
    "Point with the Wii Remote and press A, or use the D-pad. -/+ turn Home pages; Classic and GameCube L/R do too (GameCube: full clicks). Hold L with the D-pad for GameCube letter jumps. On Home, GameCube Z opens Settings and B searches. B goes back on other screens; HOME (GameCube Start) opens the HOME Menu; on a Channels banner, GameCube Start plays the game instead.":
        "위모컨으로 가리키고 A를 누르거나 십자 버튼을 사용하세요. -/+로 홈 페이지를 넘깁니다. 클래식과 게임큐브는 L/R도 됩니다 (게임큐브는 끝까지 눌러 클릭). 게임큐브에서 L을 누른 채 십자 버튼으로 글자를 건너뜁니다. 홈에서 Z는 설정, B는 검색입니다. 다른 화면에서는 B로 돌아가고 HOME (게임큐브 Start)으로 HOME 메뉴를 엽니다. 채널 배너에서는 게임큐브 Start가 게임을 시작합니다.",
    "You're all set":
        "준비 완료",
    "Next":
        "다음",
    "Skip":
        "건너뛰기",
    "Let's go":
        "시작하기",
    "Tutorial":
        "자습서",
    "Show":
        "표시",
    "Credits and license":
        "크레딧 및 라이선스",
    "The credits could not be unpacked. NOTICE.md, in the source and in each release, lists every piece of RiftWii with its origin and license.":
        "크레딧을 풀지 못했습니다. 소스와 각 릴리스에 있는 NOTICE.md에 RiftWii의 모든 부분과 그 출처, 라이선스가 나와 있습니다.",
    "View":
        "보기",
    "Adapter: working":
        "어답터：작업중",
    "Adapter: working. For rumble, plug in its gray USB plug too.":
        "어답터：작업중. 진동을 쓰려면 회색 USB 플러그도 꽂으세요.",
    "Adapter: starting...":
        "어답터：시작중...",
    "Adapter: another program is using it, waiting":
        "어답터：다른 프로그램에서 사용 중이고, 대기 중",
    "Adapter: it did not answer ({1}), trying again":
        "어답터：({1})에 응답하지 않음, 다시 시도",
    "Adapter: not found. Plug in its black USB plug.":
        "어댑터: 찾을 수 없습니다. 검은색 USB 플러그를 연결하세요.",
    "Press buttons on a controller in the adapter, or on a USB pad, to see them here. In a game that supports the GameCube controller, they fill the ports that have no controller plugged in.":
        "어댑터에 연결된 컨트롤러나 USB 컨트롤러의 버튼을 누르면 이곳에 표시됩니다. 게임큐브 컨트롤러를 지원하는 게임에서는 컨트롤러가 연결되지 않은 포트를 채우게 됩니다.",
    "This IOS has no USB HID (IOS{1}). Choose IOS 58 or a d2x cIOS as the Menu IOS.":
        "이 IOS에는 USB HID (IOS{1}) 기능이 없습니다. 메뉴 IOS로 IOS 58 또는 d2x cIOS를 선택하세요.",
    "Port {1}":
        "포트 {1}",
    "nothing plugged in":
        "연결되지 않음",
    "Check":
        "확인",
    "Asking GitHub...":
        "GitHub에 요청 중...",
    "RiftWii {1} is out: {2}":
        "RiftWii {1} 출시: {2}",
    "RiftWii {1} is the newest version.":
        "RiftWii {1}이(가) 최신 버전입니다.",
    "Could not check: {1}":
        "확인할 수 없음: {1}",
    "Favourites":
        "즐겨찾기",
    "Favourite":
        "즐겨찾기",
    "No favourite is on these drives. Mark games on their page. Press 1 for all games.":
        "이 드라이브에는 즐겨찾기가 없습니다. 각 게임 페이지에서 게임을 즐겨찾기로 표시하세요. 모든 게임을 보려면 1번을 누르세요.",
    "Could not save the settings to the SD card.":
        "SD 카드에 설정을 저장할 수 없었습니다.",
    "Video mode":
        "비디오 모드",
    "Game language":
        "게임 언어",
    "The console's":
        "본체 설정",
    "Automatic":
        "자동",
    "Japanese":
        "일본어",
    "English":
        "영어",
    "German":
        "독일어",
    "French":
        "프랑스어",
    "Spanish":
        "스페인어",
    "Italian":
        "이탈리아어",
    "Dutch":
        "네덜란드어",
    "Chinese (simplified)":
        "중국어 (간체)",
    "Chinese (traditional)":
        "중국어 (번체)",
    "Korean":
        "한국어",
    "The TV signal the game sends. PAL 50 Hz needs a TV that takes it, 480p a component cable.":
        "게임이 출력하는 TV 신호입니다. PAL 50Hz 방식은 이를 지원하는 TV가 필요하며, 480p는 컴포넌트 케이블이 필요합니다.",
    "Online server":
        "온라인 서버",
    "Home tiles":
        "홈 타일",
    "Covers":
        "커버",
    "Names":
        "이름",
    "Shelf":
        "선반",
    "Carousel":
        "캐러셀",
    "3D covers":
        "3D 커버",
    "Plays with":
        "지원 컨트롤러",
    "Channels":
        "채널",
    "Channel corners":
        "채널 모서리",
    "Square corners":
        "각진 모서리",
    "Slightly round":
        "살짝 둥근 모서리",
    "Round corners":
        "둥근 모서리",
    "Extra round":
        "더 둥근 모서리",
    "Grid spacing":
        "타일 간격",
    "Roomy":
        "넓게",
    "Widescreen menu":
        "와이드화면 메뉴",
    "Screen size":
        "화면 크기",
    "Custom (no wfc_domain set)":
        "커스텀 (wfc_domain 설정되지 않음)",
    "Getting covers: {1} left":
        "GameTDB에서 커버 가져오는 중: {1} 개 남음",
    "Covers could not be downloaded ({1}). To try again, use Settings > Online > Download missing covers.":
        "커버를 다운로드할 수 없습니다 ({1}). 다시 시도하려면 설정 > 온라인 > 없는 커버 다운로드를 이용하세요.",
    "Cover":
        "커버",
    "Download again":
        "다시 다운로드",
    "GameTDB cover":
        "GameTDB 표지",
    "Choose cover":
        "표지 선택",
    "Second cover":
        "두 번째 표지",
    "The mod's cover":
        "모드의 표지",
    "Third cover":
        "세 번째 표지",
    "Fourth cover":
        "네 번째 표지",
    "First":
        "첫 번째",
    "Second":
        "두 번째",
    "GameTDB has only one cover for this game.":
        "GameTDB에는 이 게임의 표지가 하나뿐입니다.",
    "Downloading the cover...":
        "커버 다운로드 중...",
    "Cover downloaded.":
        "커버가 다운로드되었습니다.",
    "GameTDB has no cover for this game.":
        "GameTDB에 이 게임의 표지 이미지가 없습니다.",
    "Could not download the cover: {1}":
        "커버를 다운로드할 수 없음: {1}",
    "Menu sounds":
        "메뉴 사운드",
    "Normal":
        "보통",
    "Quiet":
        "조용함",
    "Quitting a game":
        "게임을 종료하면",
    "Back to RiftWii":
        "RiftWii로 돌아가기",
    "Menu music":
        "메뉴 음악",
    "In-game screenshots":
        "게임 내 스크린샷",
    "Launch music":
        "실행 중 음악",
    "Keep playing":
        "계속 재생",
    "Fade out":
        "페이드 아웃",
    "The Channels view already plays a game's banner music on its banner screen.":
        "채널 보기에서는 배너 화면에서 게임의 배너 음악이 이미 재생됩니다.",
    "Disc art":
        "디스크 이미지",
    "On a Wii U the GameCube adapter may only work in game from the lower back USB port.":
        "Wii U에서는 게임 중에 게임큐브 어댑터가 후면 아래쪽 USB 포트에서만 작동할 수 있습니다.",
    "This game needs nearly all of the Wii's memory, and this RVZ's {1} KiB blocks take about {2} KB of it in game: Newer Super Mario Bros. Wii crashed that way. If it crashes, convert the RVZ again in Dolphin with a block size of 32 KiB.":
        "이 게임은 Wii의 메모리를 거의 전부 사용하며, 이 RVZ의 {1} KiB 블록은 게임 중에 약 {2} KB를 차지합니다. Newer Super Mario Bros. Wii가 이 때문에 멈췄습니다. 멈추면 Dolphin에서 블록 크기 32 KiB로 RVZ를 다시 변환하세요.",
    "Packs on USB are experimental; if it fails, copy them to SD.":
        "USB의 팩은 실험적인 기능입니다. 실패할 경우 SD 카드로 복사하세요.",
    "RVZ is experimental for GameCube games; if it fails, use an ISO copy.":
        "GameCube 게임의 RVZ는 실험적인 기능입니다. 실패할 경우 ISO 사본을 사용하세요.",
    "Play at your own risk:":
        "사용 시 발생하는 문제는 사용자의 책임입니다:",
    "CTGP Revolution starts offline only from RiftWii: online and LAN play are off, and the ghosts you save can't be uploaded.":
        "RiftWii에서 CTGP Revolution은 오프라인 전용으로 실행됩니다. 온라인 및 LAN 플레이는 꺼지며, 저장한 고스트는 업로드할 수 없습니다.",
    "CTGP-R's channel (sd:/apps/ctgpr/boot.dol) is missing, so nothing was started. Put CTGP-R's apps/ctgpr folder on the SD card.":
        "CTGP-R 채널(sd:/apps/ctgpr/boot.dol)이 없어 아무것도 시작되지 않았습니다. CTGP-R의 apps/ctgpr 폴더를 SD 카드에 넣어 주세요.",
    "CTGP-R's settings file (sd:/ctgpr/config.ini) could not be written, so nothing was started. Check that the SD card is not locked or full.":
        "CTGP-R 설정 파일(sd:/ctgpr/config.ini)을 쓸 수 없어 아무것도 시작되지 않았습니다. SD 카드가 잠겨 있거나 가득 찼는지 확인해 주세요.",
    "CTGP-R can't start Mario Kart Wii from the SD card, because CTGP-R uses the SD card for its own files. Put Mario Kart Wii on a USB drive, or use the disc.":
        "CTGP-R은 SD 카드를 자체 파일용으로 사용하므로 SD 카드에서 마리오 카트 Wii를 시작할 수 없습니다. 마리오 카트 Wii를 USB 드라이브에 넣거나 디스크를 사용해 주세요.",
    " (and {1} more)":
        " (그리고 {1} 개 더)",
    "Code builds on the USB drive won't work. Move {1} to the SD card.":
        "USB 드라이브에서 빌드된 코드는 작동하지 않습니다. {1}을(를) SD 카드로 이동하세요.",
    "This won't work: code builds like Project+ have to be on the SD card, not the USB drive. Move {1} to the same spot on your SD card and try again. Your games can stay on USB.":
        "이 방법으로는 작동하지 않습니다. 프로젝트+와 같은 커스텀 빌드는 USB 드라이브가 아닌 SD 카드에 있어야 합니다. {1}을(를) SD 카드의 동일한 위치로 옮긴 후 다시 시도해 보세요. 게임 파일은 USB에 그대로 두어도 됩니다.",
    "Code builds need the game on USB or disc, not the SD card.":
        "코드 빌드를 실행하려면 게임이 SD 카드가 아닌 USB나 디스크에 있어야 합니다.",
    "{1} is on the USB drive: the game has to be there too.":
        "{1}이(가) USB 드라이브에 있습니다: 게임도 그곳에 있어야 합니다.",
    "This won't work: {1} is on the USB drive, and RiftWii reads the USB drive during a game only when the game is on it too. Put the game on the USB drive, or put {1} in the riftwii folder on your SD card.":
        "이 방법은 작동하지 않습니다: {1} 파일이 USB 드라이브에 있는데, RiftWii는 게임 파일도 해당 USB 드라이브에 있을 때만 게임 실행 중 USB 드라이브를 읽어오기 때문입니다. 게임을 USB 드라이브로 옮기거나, SD 카드의 riftwii 폴더에 {1} 파일을 넣으세요.",
    "Updating RiftWii":
        "RiftWii 업데이트",
        "RiftWii {1} is out. Installing it now; this takes a few minutes.":
        "RiftWii {1}이(가) 출시되었습니다. 지금 설치 중이며 몇 분 걸립니다.",
    "Downloading RiftWii ({1} of {2} MB)":
        "RiftWii 다운로드 중 ({1} / {2} MB)",
    "Downloading RiftWii...":
        "RiftWii 다운로드 중...",
    "Downloading plugins ({1} of {2} MB)":
        "플러그인 다운로드 중 ({1} / {2} MB)",
    "Downloading plugins...":
        "플러그인 다운로드 중...",
    "Checking the download...":
        "다운로드 확인 중...",
    "Writing to the SD card...":
        "SD 카드에 쓰는 중...",
    "Update failed":
        "업데이트 실패",
    "RiftWii {1} could not be installed: {2}. This version keeps working; the new one is at {3}":
        "RiftWii {1}을(를) 설치할 수 없습니다: {2}. 현재 버전은 계속 작동하며, 새 버전은 {3}에 있습니다.",
    "OK":
        "확인",
    "RiftWii updated":
        "RiftWii 업데이트됨",
    "RiftWii {1} is installed ({2}). Restart RiftWii now to use it?":
        "RiftWii {1}이(가) ({2})에 설치되었습니다. 지금 RiftWii를 재시작해서 사용할까요?",
    "Later":
        "나중에",
    "RiftWii {1} is installed. Start RiftWii again to use it.":
        "RiftWii {1}이(가) 설치되었습니다. 사용하려면 RiftWii를 다시 시작하세요.",
    "Update available":
        "업데이트 가능",
    "Not now":
        "지금 안 함",
    "Are you sure?":
        "정말 확실한가요?",
    "No release is out yet. This is RiftWii {1}.":
        "아직 출시된 버전이 없습니다. 이것은 RiftWii {1}입니다.",
    "SD card: {1}":
        "SD 카드: {1}",
    "USB drive: {1}":
        "USB 드라이브: {1}",
    "Drive problem":
        "드라이브 문제",
    "Wii U drive":
        "Wii U 드라이브",
    "USB: a Wii U drive (RiftWii leaves it alone)":
        "USB: Wii U 드라이브 (RiftWii는 사용하지 않음)",
    "USB: Dragon Quest X's drive":
        "USB: 드래곤 퀘스트 X 드라이브",
    "Encrypted drive":
        "암호화된 드라이브",
    "USB: an encrypted drive, maybe Dragon Quest X's (left alone)":
        "USB: 암호화된 드라이브, 드래곤 퀘스트 X의 것일 수도 있음 (RiftWii는 사용하지 않음)",
    "The USB drive plugged in is encrypted: it may be Dragon Quest X's drive, or a Wii U's own drive. RiftWii can't read it without this Wii's WFS key (sd:/riftwii/wfskey.bin), so it leaves it alone. If it holds Dragon Quest X, keep it as it is: the game starts from the Wii's channels.":
        "연결된 USB 드라이브는 암호화되어 있습니다. 드래곤 퀘스트 X의 드라이브이거나 Wii U 본체의 드라이브일 수 있습니다. 이 Wii의 WFS 키(sd:/riftwii/wfskey.bin)가 없으면 RiftWii가 읽을 수 없으므로 사용하지 않습니다. 드래곤 퀘스트 X가 들어 있다면 그대로 두세요. 게임은 Wii 채널에서 시작됩니다.",
    "Games on that drive are not listed. Check the drive on a computer; details are in sd:/riftwii/session.log.":
        "해당 드라이브의 게임이 목록에 표시되지 않습니다. 컴퓨터에서 드라이브를 확인해 보세요오. 자세한 내용은 sd:/riftwii/session.log 파일에서 확인할 수 있습니다.",
    "SD card problems":
        "SD 카드 문제",
    "The SD card had trouble while the last game was saving. The details are in sd:/riftwii/cardlog.txt; please send that file to the RiftWii developers.":
        "마지막 게임을 저장하는 도중 SD 카드에 문제가 발생했습니다. 자세한 내용은 sd:/riftwii/cardlog.txt 파일에 기록되어 있으니, 해당 파일을 RiftWii 개발자에게 보내주세요.",
    "Before you play":
        "플레이하기 전",
    "Press Start again to play.":
        "게임을 시작하려면 시작을 다시 누르세요.",
    "Game cIOS":
        "게임 cIOS",
    "Add RiftWii to the Wii Menu?":
        "Wii 메뉴에 RiftWii를 추가할까요?",
    "RiftWii can have a channel on the Wii Menu, so it starts without the Homebrew Channel. The channel only starts RiftWii from your SD card: RiftWii's updates keep working and the channel never needs reinstalling. The channel installer opens, then brings you back here. Settings can open it again later.":
        "RiftWii는 Wii 메뉴에 채널을 생성할 수 있어 홈브류 채널을 거치지 않고도 바로 실행할 수 있습니다. 이 채널은 SD 카드의 RiftWii를 실행하는 방식이므로, RiftWii를 업데이트해도 채널을 재설치할 필요가 없습니다. 채널 설치 프로그램을 실행하면 다시 이 화면으로 돌아오게 되며, 나중에 설정 메뉴를 통해 다시 실행할 수도 있습니다.",
    "Open installer":
        "설치 프로그램 열기",
    "No thanks":
        "아니요",
    "Installed":
        "설치됨",
    "Add":
        "추가",
    "Open the channel installer?":
        "채널 설치 프로그램을 열까요?",
    "Open":
        "열기",
    "Cancel":
        "취소",
    "and {1} more":
        "외 {1}개",
    "No online play":
        "온라인 플레이 없음",
    "Left to the pack":
        "팩에 맡김",
    "Nothing picked in this mod":
        "이 모드에서 선택한 항목 없음",
    "{1} is switched on, but none of its options are picked, so it would change nothing. Turn it off and start the game?":
        "{1}이(가) 켜져 있지만 선택한 옵션이 없어 아무것도 바뀌지 않습니다. 끄고 게임을 시작할까요?",
    "The RiftWii channel":
        "RiftWii 채널",
    "Opening the installer for":
        "설치 프로그램 열기",
    "RiftWii starts again when it is done.":
        "RiftWii는 작업이 완료되면 다시 시작됩니다.",
    "Copy apps/riftwii_channel from the RiftWii zip to the SD card first":
        "먼저 RiftWii zip 파일에서 apps/riftwii_channel을 SD 카드로 복사",
    "Dolphin checks real signatures, so the channel can only be installed on a Wii":
        "돌핀은 실제 서명을 확인하므로, 해당 채널은 Wii에서만 설치할 수 있음",
    "Installing the channel needs a d2x cIOS in slot 249, 250 or 251":
        "채널을 설치하려면 슬롯 249, 250 또는 251에 d2x cIOS가 필요함",
    "this start of RiftWii has no hardware access, which the installer needs. Start RiftWii from the Homebrew Channel or the RiftWii channel (version 9 or newer)":
        "이번 RiftWii는 하드웨어 접근 없이 실행되었으며, 설치 프로그램에는 이것이 필요함. Homebrew Channel이나 RiftWii 채널(버전 9 이상)에서 RiftWii를 실행하세요",
    "(Log: sd:/riftwii/session.log)":
        "(로그: sd:/riftwii/session.log)",
    "RiftWii needs an SD card":
        "RiftWii에는 SD 카드 필요",
    "USB mode is not supported yet":
        "USB 모드는 아직 미지원",
    "No SD card was found":
        "SD 카드를 찾을 수 없음",
    "RiftWii was started from a USB drive. It keeps its settings, logs and saves on the SD card, so for now it needs one to run. Copy the sd-card folder from the RiftWii zip to a FAT32 SD card, put the card in the Wii and start RiftWii from it.":
        "RiftWii는 USB 드라이브에서 실행됩니다. 설정, 로그, 저장 데이터는 SD 카드에 기록되므로 현재 실행을 위해서는 SD 카드가 필요합니다. RiftWii 압축 파일에 포함된 'sd-card' 폴더를 FAT32 형식의 SD 카드에 복사한 뒤, 해당 카드를 Wii에 연결하고 RiftWii를 실행하세요.",
    "RiftWii keeps its settings, logs and saves on the SD card and could not read one. Put a FAT32 SD card in the Wii with the sd-card folder from the RiftWii zip on it, then start RiftWii again.":
        "RiftWii는 설정, 로그, 세이브 파일을 SD 카드에 저장하는데, 현재 SD 카드를 읽을 수 없는 상태입니다. RiftWii 압축 파일에 포함된 'sd-card' 폴더를 FAT32 형식의 SD 카드에 담아 Wii에 삽입한 후, RiftWii를 다시 실행해 보세요.",
    "Need a card? Scan this.":
        "카드가 필요한가요? 이것을 스캔하세요.",
    "The SD card could not be read":
        "SD 카드를 읽을 수 없음",
    "RiftWii started again and could not read the SD card this time. Press Try again. If that doesn't help, turn the Wii off, push the card in firmly and start RiftWii again.":
        "RiftWii가 다시 시작되었지만 이번에는 SD 카드를 읽을 수 없었습니다. '다시 시도'를 누르세요. 그래도 안 되면 Wii를 끄고 카드를 끝까지 밀어 넣은 뒤 RiftWii를 다시 실행하세요.",
    "Try again":
        "다시 시도",
    "The SD card was read.":
        "SD 카드를 읽었습니다.",
    "Is this a burned disc?":
        "이것은 구운 디스크인가요?",
    "The drive could not read this disc. If it is a burned disc, RiftWii can read it through d2x on older Wiis (later Wii drives read only Nintendo discs). Burned discs can wear out the disc drive sooner: use them at your own risk. The menu then restarts under IOS{1} for this session.":
        "드라이브가 이 디스크를 읽을 수 없습니다. (신형 Wii 드라이브는 정품 Nintendo 디스크만 인식하지만) 구형 Wii의 경우 d2x를 통해 RiftWii로 구운 디스크를 읽을 수 있습니다. 구운 디스크는 드라이브의 수명을 단축시킬 수 있으므로 사용 시 주의가 필요합니다. 이후 해당 세션 동안 메뉴가 IOS{1} 기반으로 재시작됩니다.",
    "Burned disc: it wears the Wii's disc drive more than a pressed disc does. Play at your own risk.":
        "복사한 디스크는 정품 디스크보다 Wii의 디스크 드라이브에 더 많은 무리를 줍니다. 사용 시 발생하는 문제는 전적으로 사용자의 책임입니다.",
    "Try with d2x":
        "d2x로 시도",
    "The menu runs under IOS{1} for this session, to read burned discs. Pick the disc.":
        "이번 세션에서는 구워진 디스크를 읽기 위해 IOS{1}로 메뉴가 실행됩니다. 디스크를 선택하세요.",
    "The drive cannot read this disc, even through d2x. Later Wii drives read only Nintendo discs, never burned ones; on an older Wii, the burn may be bad.":
        "d2x를 사용하더라도 드라이브가 이 디스크를 읽을 수 없습니다. 이후에 출시된 Wii 드라이브는 닌텐도 정품 디스크만 읽을 수 있고 구운 디스크는 인식하지 못하며, 구형 Wii의 경우 디스크가 제대로 구워지지 않았을 수도 있습니다.",
    "The drive cannot read this disc. If it is a burned disc, RiftWii needs a d2x cIOS to read it.":
        "드라이브가 이 디스크를 읽을 수 없습니다. 구운 디스크인 경우, RiftWii에서 이를 읽으려면 d2x cIOS가 필요합니다.",
    "RiftWii could not restart. Start it again from the Homebrew Channel.":
        "RiftWii를 다시 시작할 수 없습니다. 홈브류 채널에서 다시 시작해 주세요.",
    "1 game":
        "게임 1 개",
    "{1} games":
        "{1} 개 게임",
    "Search \"{1}\"":
        "\"{1}\" 검색",
    "No game matches \"{1}\". Press 1 for all games.":
        "\"{1}\"에 일치하는 게임이 없습니다. 모든 게임을 보려면 1을 누르세요.",
    "1: all games":
        "1: 모든 게임",
    "Search games":
        "게임 검색",
    "Search":
        "검색",
    "Space":
        "공간",
    "Clear":
        "지우기",
    "Del":
        "삭제",
    "Homebrew Channel":
        "홈브류 채널",
    "Wii Menu":
        "Wii 메뉴",
    "Power off":
        "전원 종료",
    "HOME Menu":
        "홈 메뉴",
    "Close":
        "닫기",
    "Sending a report":
        "보고서 전송",
    "Gathering the logs and sending them. This can take half a minute...":
        "로그를 수집하여 전송합니다. 이 작업은 30초 정도 걸릴 수 있습니다...",
    "Report not sent":
        "보고서가 전송되지 않았음",
    "It could not be sent: {1}. It is saved on the SD card as sd:/riftwii/report.txt: send that file instead.":
        "전송할 수 없었습니다: {1}. 해당 파일은 SD 카드에 sd:/riftwii/report.txt로 저장되었으니, 대신 이 파일을 보내주세요.",
    "It could not be sent or saved: {1}":
        "전송하거나 저장할 수 없음: {1}",
    "Send this link to whoever is helping you, or scan the code with a phone:":
        "도움을 주고 있는 분께 이 링크를 보내거나, 휴대폰으로 코드 스캔:",
    "The report was too big, so parts of it were left out.":
        "보고서가 너무 커서 일부를 뺐습니다.",
    "Report sent":
        "보고서 보내기",
    "It holds RiftWii's logs and settings, the game's choices and packs, and which console, IOS and controllers this is. It goes to dpaste.com, or paste.rs when dpaste.com can't be reached, where anyone with its link can read it.":
        "이곳에는 RiftWii의 로그와 설정, 게임 내 선택 사항 및 팩 정보, 그리고 사용 중인 콘솔, IOS, 컨트롤러 정보가 담겨 있습니다. 이 정보는 dpaste.com(접속 불가 시 paste.rs)로 전송되며, 링크를 가진 사람이라면 누구나 내용을 확인할 수 있습니다.",
    "RiftWii crashed last time":
        "지난번에 RiftWii가 충돌했음",
    "The game crashed last time":
        "지난번에 게임이 튕겼음",
    "The last launch failed":
        "마지막 실행에 실패했음",
    "RiftWii ran out of memory last time":
        "지난번에 RiftWii의 메모리가 부족했음",
    "RiftWii ran out of memory and restarted.":
        "RiftWii의 메모리가 부족해서 다시 시작했습니다.",
    "Send a report of what happened?":
        "무슨 일이 있었는지에 대한 보고서를 보낼까요?",
    "Send":
        "보내기",
    "Send a problem report":
        "문제 보고서 보내기",
    "Send a problem report?":
        "문제 보고서를 보낼까요?",
    "Left as it was.":
        "변경하지 않았습니다.",
    "Theme":
        "테마",
    "Default":
        "기본",
    "No themes in sd:/riftwii/themes. The zip's themes folder has one to copy there.":
        "sd:/riftwii/themes 경로에 테마가 없습니다. 압축 파일 내의 themes 폴더에 해당 경로로 복사할 수 있는 테마가 하나 들어 있습니다.",
    "Restart the menu?":
        "메뉴를 다시 시작할까요?",
    "Restart":
        "재시작",
    "Theme: {1}":
        "테마: {1}",
    "Clock":
        "시계",
    "12-hour":
        "12시간",
    "24-hour":
        "24시간",
    "Menu font":
        "메뉴 글꼴",
    "Add a picture:":
        "사진 추가:",
    "The Wii Menu's font could not be read, so RiftWii's is used.":
        "Wii 메뉴의 글꼴을 읽을 수 없어 RiftWii의 글꼴이 사용되었습니다.",
    "Files from a Mac on the SD card":
        "SD 카드에 있는 Mac의 파일",
    "This SD card has hidden files that macOS makes when it copies (names that start with \"._\"). RiftWii skips them, but they fill the card and can confuse other homebrew. To remove them, put the card in your Mac, open Terminal and type: dot_clean -m /Volumes/ followed by the card's name. On Windows, delete the files whose names start with \"._\".":
        "이 SD 카드에는 macOS가 파일을 복사할 때 생성하는 숨김 파일(이름이 \"._\"로 시작하는 파일)이 포함되어 있습니다. RiftWii는 이 파일들을 무시하고 넘어가지만, 카드 용량을 차지할 뿐만 아니라 다른 홈브류 프로그램에 혼란을 줄 수 있습니다. 이를 제거하려면 카드를 Mac에 연결한 뒤 터미널을 열고 `dot_clean -m /Volumes/`를 입력한 다음 카드 이름을 이어서 입력하십시오. 윈도우의 경우, 이름이 \"._\"로 시작하는 파일을 삭제하면 됩니다.",
    "RiftWii doesn't play CISO files. Convert it to ISO or RVZ with Dolphin (right-click the game, Convert File).":
        "RiftWii는 CISO 파일을 실행하지 않습니다. Dolphin으로 ISO 또는 RVZ로 변환하세요(게임을 오른쪽 클릭, 파일 변환).",
    "This code mod can't start":
        "이 코드 모드는 시작되지 않음",
    "Start with RiftWii's extras?":
        "RiftWii의 추가 기능과 함께 시작할까요?",
    "Most code mods run with RiftWii's extras. If one stays on a black screen, start it without. Set Extras on the Mods page to stop this question.":
        "대부분의 코드 모드는 RiftWii의 추가 기능과 함께 실행됩니다. 화면이 검은 채로 멈추면 추가 기능 없이 시작하세요. 모드 페이지에서 추가 기능을 정하면 이 질문이 나오지 않습니다.",
    "Back to RiftWii, game settings":
        "RiftWii로 돌아가기, 게임 설정",
    "Extras":
        "추가 기능",
    "Crash logs":
        "충돌 기록",
    "On: the way back to RiftWii, Reset, this page's game settings, the 480p fix and online play. Off: as the mod's own loader. Ask every launch: this question at every launch.":
        "켬: RiftWii로 돌아가기, 리셋, 이 페이지의 게임 설정, 480p 수정, 온라인 플레이. 끔: 모드 자체 로더처럼. 시작할 때마다 묻기: 시작할 때마다 이 질문을 합니다.",
    "Off: no crash report. On: saves a crash report to the SD card if {1} crashes, using about 4 KB of the game's memory (some mods freeze with it on).":
        "끔: 충돌 기록 없음. 켬: {1}이(가) 충돌하면 SD 카드에 기록을 저장하며, 게임 메모리를 약 4 KB 사용합니다(켜면 멈추는 모드도 있습니다).",
    "Could not write sd:/riftwii/codemods.txt: the answer lasts until RiftWii closes.":
        "sd:/riftwii/codemods.txt에 쓸 수 없습니다. 이 선택은 RiftWii를 닫을 때까지만 유지됩니다.",
    "This answer was not kept: sd:/riftwii/codemods.txt can't take it now.":
        "이 선택은 저장되지 않았습니다. 지금은 sd:/riftwii/codemods.txt에 넣을 수 없습니다.",
    "Ask every launch":
        "시작할 때마다 묻기",
    "With extras":
        "추가 기능 사용",
    "Without extras":
        "추가 기능 없이",
    "As the mod's own loader":
        "모드 자체 로더와 같이",
    "{1} has more codes than the game has room for ({2}, room for {3}). It needs the file gameconfig.txt (or gc.txt) from the same download as the mod. Copy it into the mod's own folder on the SD card, {4}, so it can't replace another mod's. Not in the download? Ask whoever made the mod.":
        "{1}에 포함된 코드의 수가 게임이 수용할 수 있는 한도({2}, 수용 한도: {3})를 초과합니다. 이 모드와 함께 제공된 gameconfig.txt (또는 gc.txt) 파일이 필요합니다. 다른 모드의 파일을 덮어쓰지 않도록, 해당 파일을 SD 카드 내 모드 전용 폴더인 {4}에 복사해 넣으세요. 만약 다운로드 파일에 해당 파일이 없다면 모드 제작자에게 문의하세요.",
    "The codes take {1}, but {2} only makes room for {3}. Turn off some cheats on this game's Cheats page, or turn off a code mod.":
        "해당 코드는 {1}을(를) 필요로 하지만, {2}은(는) {3}을(를) 위한 공간만 확보합니다. 이 게임의 치트 페이지에서 일부 치트를 끄거나 코드 모드를 비활성화하세요.",
    "Aspect ratio":
        "화면비",
    "Wii Remote speaker":
        "Wii 리모컨 스피커",
    "Region strings fix":
        "지역 문자열 수정",
    "Controllers act as":
        "컨트롤러 역할",
    "Classic":
        "클래식",
    "Controls from a pack: 'Controllers act as' is off.":
        "팩이 자체 조작을 사용하므로 '컨트롤러 역할'은 꺼집니다.",
    "Pack not checked: 'Controllers act as' is off.":
        "팩을 확인할 수 없어 '컨트롤러 역할'은 꺼집니다.",
    "Sideways":
        "가로",
    "Pointing":
        "포인팅",
    "Each GameCube controller plays as a Classic Controller (port 1 as Wii Remote 1 and so on), for games that take one.":
        "각 게임큐브 컨트롤러가 클래식 컨트롤러로 작동합니다(포트 1은 Wii 리모컨 1 등). 지원하는 게임용입니다.",
    "Default: GameCube controllers work only in games made for them. Pick a Wii controller for them to play as one in this game.":
        "기본: 게임큐브 컨트롤러는 전용 게임에서만 작동합니다. Wii 컨트롤러를 고르면 이 게임에서 그 컨트롤러처럼 쓸 수 있습니다.",
    "Each Classic Controller plays as a GameCube controller in the first free port, for games that take GameCube controllers but not a Classic Controller. ZR and ZL are Z, + and - are Start. Its HOME opens the HOME Menu, and the game doesn't see the Wii Remote it's plugged into. In a game where RiftWii can't open the HOME Menu, the game sees that Wii Remote with nothing plugged in, and the Classic Controller's HOME is its HOME. If all four ports are taken, the game gets it as a Classic Controller instead.":
        "각 클래식 컨트롤러가 비어 있는 첫 포트의 게임큐브 컨트롤러로 작동합니다. 게임큐브 컨트롤러는 지원하지만 클래식 컨트롤러는 지원하지 않는 게임용입니다. ZR과 ZL은 Z, +와 -는 START입니다. 클래식 컨트롤러의 HOME으로 홈 메뉴를 열 수 있으며, 연결된 Wii 리모컨은 게임에서 보이지 않습니다. RiftWii가 홈 메뉴를 열 수 없는 게임에서는 그 Wii 리모컨이 아무것도 연결되지 않은 리모컨으로 게임에 보이고, 클래식 컨트롤러의 HOME이 그 리모컨의 HOME이 됩니다. 네 포트가 모두 사용 중이면 게임에는 클래식 컨트롤러로 보입니다.",
    "In games where RiftWii can read it, a Classic Controller plays the same way (its right stick as the C-stick, - as -, HOME as HOME), with its own Wii Remote's number if no GameCube controller or other Classic Controller uses it, otherwise the first number free, waiting while none is.":
        "RiftWii가 읽을 수 있는 게임에서는 클래식 컨트롤러도 같은 방식으로 작동합니다(오른쪽 스틱이 C스틱, -가 -, HOME이 HOME). 연결된 Wii 리모컨의 번호를 게임큐브 컨트롤러나 다른 클래식 컨트롤러가 쓰지 않으면 그 번호, 쓰면 비어 있는 첫 번호가 되며, 빈 번호가 없으면 생길 때까지 기다립니다.",
    "Wii Remote + Nunchuk":
        "Wii 리모컨 + 눈차크",
    "Each GameCube controller plays as a Wii Remote with a Nunchuk (port 1 as Wii Remote 1 and so on): X shakes it, the C-stick moves the pointer.":
        "각 게임큐브 컨트롤러가 눈차크를 연결한 Wii 리모컨으로 작동합니다(포트 1은 Wii 리모컨 1 등). X로 흔들기, C스틱으로 포인터 이동.",
    "Sideways Wii Remote":
        "가로로 든 Wii 리모컨",
    "Each GameCube controller plays as a Wii Remote held sideways (port 1 as Wii Remote 1 and so on): A is 2, B is 1, the control stick is its D-pad, the C-stick tilts it or aims, a tap of L toggles the pointer, R shakes it.":
        "각 게임큐브 컨트롤러가 가로로 든 Wii 리모컨으로 작동합니다(포트 1은 Wii 리모컨 1 등). A는 2, B는 1, 컨트롤 스틱은 십자 버튼, C 스틱으로 기울이거나 포인터를 움직이고, L을 누를 때마다 포인터를 표시하거나 숨기며, R로 흔듭니다.",
    "In a game where RiftWii can't read Classic Controllers, the game gets them as Classic Controllers.":
        "RiftWii가 클래식 컨트롤러를 읽을 수 없는 게임에서는 게임이 클래식 컨트롤러로 받습니다.",
    "A code build doesn't use it.":
        "코드 빌드에서는 사용되지 않습니다.",
    "Not in this game: it clears the memory RiftWii needs for this.":
        "이 게임에서는 사용할 수 없습니다. 게임이 RiftWii에 필요한 메모리를 지웁니다.",
    "Pointing Wii Remote":
        "화면을 가리키는 Wii 리모컨",
    "Each GameCube controller plays as a Wii Remote pointed at the screen (port 1 as Wii Remote 1 and so on): the control stick moves the pointer, X is 1, Y is 2, the C-stick tilts it, R shakes it.":
        "각 게임큐브 컨트롤러가 화면을 가리키는 Wii 리모컨으로 작동합니다(포트 1은 Wii 리모컨 1 등). 컨트롤 스틱으로 포인터를 움직이고, X는 1, Y는 2, C 스틱으로 기울이고 R로 흔듭니다.",
    "Default: an enabled pack asks for {1}, so the GameCube controllers play that way. Pick another choice to change it.":
        "기본: 켜진 팩이 {1}을(를) 요청하므로 게임큐브 컨트롤러가 그렇게 작동합니다. 바꾸려면 다른 선택지를 고르세요.",
    "Don't show again":
        "다시 표시하지 않음",
    "Games":
        "게임",
    "Menu":
        "메뉴",
    "Finding games":
        "게임 찾기",
    "Games on the SD card":
        "SD 카드의 게임",
    "Look for them":
        "찾기",
    "Don't look":
        "찾지 않기",
    "Don't look: the SD card is not searched for games, GameCube games included. For a setup with all its Wii games on a USB drive; packs, themes and saves on the card still work.":
        "찾지 않기: SD 카드에서 게임을 찾지 않으며 게임큐브 게임도 포함됩니다. Wii 게임을 모두 USB 드라이브에 두는 경우용이며, 카드의 팩, 테마, 저장 데이터는 계속 작동합니다.",
    "Online":
        "온라인",
    "More":
        "더 보기",
    "Picture":
        "화면",
    "Other":
        "기타",
    "A GameCube game goes in a folder of its own, as usb:/games/<its ID>/game.iso.":
        "게임큐브 게임은 전용 폴더에 usb:/games/<ID>/game.iso로 넣습니다.",
    "This SD card ({1} GB) is too big for code builds. Make an SD image.":
        "이 SD 카드({1} GB)는 코드 빌드용으로는 용량이 너무 큽니다. SD 이미지를 생성하세요.",
    "This won't work: this SD card is bigger than 32 GB ({1} GB, SDXC), and Brawl only reads SD cards up to 32 GB, so the build's files never load. Pick \"Make an SD image...\" under the build on the Mods page: the game then reads a small card inside a file on this one. Or copy the build to a 32 GB or smaller card.":
        "이 방법은 작동하지 않습니다. 해당 SD 카드는 32GB를 초과하는 용량({1}GB, SDXC)인 반면, 'Brawl'은 최대 32GB 용량의 SD 카드만 인식하므로 빌드 파일이 로드되지 않습니다. MOD 페이지의 빌드 항목에서 \"SD 이미지 만들기...\"를 선택하세요. 그러면 게임이 실제 SD 카드 대신 해당 파일 내의 가상 SD 카드를 인식하게 됩니다. 또는 빌드 파일을 32GB 이하 용량의 SD 카드에 복사해서 사용하세요.",
    "This won't work: code builds like Project+ read the SD card while you play, so the game can't be on the SD card too. Put it on a USB drive, use the disc, or pick \"Make an SD image...\" under the build on the Mods page.":
        "이 방법은 작동하지 않습니다. 프로젝트+와 같은 빌드는 게임을 플레이하는 동안 SD 카드를 읽어 들이기 때문에, 게임 파일 자체를 SD 카드에 함께 둘 수 없습니다. 대신 USB 드라이브를 사용하거나, 디스크를 사용하거나, 또는 MOD 페이지의 해당 빌드 항목 아래에 있는 \"SD 이미지 생성...\" 기능을 선택하세요.",
    "Make an SD image...":
        "SD 이미지 만들기...",
    "RiftWii stopped while reading the Wii Menu's font last time, so it uses its own. Send a problem report so this can be fixed.":
        "지난번 RiftWii가 Wii 메뉴의 글꼴을 읽어오는 도중 멈춘 적이 있어, 현재는 자체 글꼴을 사용하고 있습니다. 이 문제가 해결될 수 있도록 오류 보고서를 보내주세요.",
    "Report sent: {1}":
        "보고서 전송됨: {1}",
    "SD image":
        "SD 이미지",
    "Looking at the build's files...":
        "빌드 파일을 살펴보는 중...",
    "No SD image made":
        "SD 이미지가 생성되지 않았음",
    " and ":
        " 그리고 ",
    "RiftWii copies {1} into sd:/riftwii/{2} ({3}). The game then gets the image as its SD card, so it can be on the SD card too. This takes about {4} minutes.":
        "RiftWii는 {1}을(를) sd:/riftwii/{2} ({3}) 경로로 복사합니다. 그러면 게임이 해당 이미지를 SD 카드로 인식하므로, 게임 파일 또한 SD 카드에 저장할 수 있게 됩니다. 이 과정은 약 {4}분 정도 소요됩니다.",
    "It is saved in {1} parts, as a FAT32 card holds no file of 4 GB.":
        "FAT32 카드는 4GB 이상의 파일을 저장할 수 없으므로 {1}개의 파일로 나누어 저장됩니다.",
    "It replaces the {1} there now.":
        "그것은 현재 그곳에 있는 {1}을(를) 대체합니다.",
    "Make an SD image?":
        "SD 이미지를 만들까요?",
    "Make it":
        "만들기",
    "The SD card is too fragmented":
        "SD 카드가 너무 단편화되어 있습니다",
    "The free space on the SD card is too scattered. {1} would be written in more than {2} pieces, which is more than RiftWii can follow, so the game would not start from it. Free up space or format the SD card (copy its files off first), then try again. Or build it anyway.":
        "SD 카드의 빈 공간이 너무 흩어져 있습니다. {1}은(는) {2}개가 넘는 조각으로 기록되어 RiftWii가 따라갈 수 있는 수를 넘으므로 게임이 시작되지 않습니다. 공간을 확보하거나 SD 카드를 포맷한 뒤(먼저 파일을 복사해 두세요) 다시 시도하세요. 또는 그대로 만들 수도 있습니다.",
    "Build anyway":
        "그래도 만들기",
    "Making {1}":
        "{1} 만들기",
    "Stop":
        "정지",
    "{1} minutes left":
        "{1} 분 남음",
    "{1} seconds left":
        "{1} 초 남음",
    "Free space":
        "여유 공간",
    "Stopped. Nothing was kept.":
        "중단되었습니다. 아무것도 보관되지 않았습니다.",
    "{1} could not be made: {2}. Nothing was kept.":
        "{1}을(를) 생성할 수 없습니다: {2}. 아무것도 보존되지 않았습니다.",
    "GameCube":
        "게임큐브",
    "Memory Card":
        "메모리 카드",
    "Build and play":
        "만들고 플레이",
    "Stop making {1}?":
        "{1} 만들기를 중지할까요?",
    "What is made so far is deleted. It can be made again later, from the start.":
        "지금까지 만든 것은 삭제됩니다. 나중에 처음부터 다시 만들 수 있습니다.",
    "Keep going":
        "계속하기",
    "{1} can't be built":
        "{1}을(를) 만들 수 없습니다",
    "It is built from {1}, and RiftWii cannot open it on the SD card any more. Put it back in sd:/games and try again.":
        "{1}에서 만들어지는데, RiftWii가 SD 카드에서 더 이상 열 수 없습니다. sd:/games에 다시 넣고 다시 시도하세요.",
    "Building it needs {1} free on the SD card, and only {2} is free. Free some space and press Start again.":
        "만들려면 SD 카드에 {1}의 여유 공간이 필요하지만 {2}만 남아 있습니다. 공간을 확보한 뒤 시작을 다시 누르세요.",
    "Build this game first?":
        "먼저 이 게임을 만들까요?",
    "Build {1} from your {2}? This happens once.":
        "가지고 있는 {2}(으)로 {1}을(를) 만들까요? 한 번만 하면 됩니다.",
    "Needs {1}":
        "{1} 필요",
    "Once only":
        "한 번만",
    "Build it":
        "만들기",
    "Building {1}":
        "{1} 만드는 중",
    "Reading {1} and writing {2}":
        "{1} 읽고 {2} 쓰는 중",
    "{1} not built":
        "{1}을(를) 만들지 못했습니다",
    "Hold HOME and - for two seconds to leave the game.":
        "HOME과 -를 2초 동안 누르면 게임을 나갑니다.",
    "Hold L, R, Z and Start for two seconds to leave the game.":
        "L, R, Z, 스타트를 2초 동안 누르면 게임을 나갑니다.",
    "{1}/{2}/{3}":
        "{3}/{1}/{2}",
    "Not for European games":
        "유럽 게임용 아님",
    "Only with a component or HDMI cable: without one the picture stays black.":
        "컴포넌트 또는 HDMI 케이블이 있을 때만 쓰세요. 없으면 화면이 검은 채로 남습니다.",
    "Turn on":
        "켜기",
    "Wii Remote and Nunchuk":
        "Wii 리모컨과 눈차크",
    "Wii Remote, held sideways":
        "Wii 리모컨 (가로로)",
    "GameCube controls: {1}":
        "게임큐브 조작: {1}",
    "Its buttons are the game's own, as on a GameCube.":
        "버튼은 게임큐브와 같습니다.",
    "Stick":
        "스틱",
    "C-stick":
        "C스틱",
    "Saved {1}":
        "저장일 {1}",
    "{1} of {2} blocks free":
        "{2}블록 중 {1}블록 남음",
    "Working out the time left...":
        "남은 시간을 계산하는 중...",
    "Stop building {1}?":
        "{1} 만들기를 중지할까요?",
    "What is built so far is deleted. It can be built again later, from the start.":
        "지금까지 만든 것은 삭제됩니다. 나중에 처음부터 다시 만들 수 있습니다.",
    "{1} could not be built: {2}. Nothing was kept.":
        "{1}을(를) 만들 수 없습니다: {2}. 아무것도 남기지 않았습니다.",
    "About a minute":
        "약 1분",
    "About {1}-{2} minutes":
        "약 {1}~{2}분",
    "The game stopped.":
        "게임이 멈췄습니다.",
    "Press HOME or A to go back to RiftWii and send a problem report.":
        "HOME이나 A를 누르면 RiftWii로 돌아가 문제 보고를 보낼 수 있습니다.",
    "Press HOME or A to go back to the Homebrew Channel. RiftWii offers to send a problem report when it next starts.":
        "HOME이나 A를 누르면 홈브류 채널로 돌아갑니다. 다음에 RiftWii를 시작하면 문제 보고를 보낼지 묻습니다.",
    "Press HOME or A to go back to the Wii Menu. RiftWii offers to send a problem report when it next starts.":
        "HOME이나 A를 누르면 Wii 메뉴로 돌아갑니다. 다음에 RiftWii를 시작하면 문제 보고를 보낼지 묻습니다.",
    "Turn the Wii off and on again. RiftWii offers to send a problem report when it next starts.":
        "Wii를 껐다가 다시 켜세요. 다음에 RiftWii를 시작하면 문제 보고를 보낼지 묻습니다.",
    "Called from":
        "호출한 곳",
    "Hold HOME for two seconds to leave the game.":
        "HOME을 2초 동안 누르면 게임을 나갑니다.",
    "1 block":
        "1블록",
    "{1} blocks":
        "{1}블록",
    "Add a save":
        "저장 데이터 추가",
    "Add a save from the SD card":
        "SD 카드에서 저장 데이터 추가",
    "Restore an older save":
        "이전 저장 데이터로 되돌리기",
    "Go back to how your save was on a day you pick.":
        "고른 날의 저장 데이터 상태로 되돌립니다.",
    "Go back to how the shared memory card was on a day you pick, for every game on it.":
        "고른 날의 공유 메모리 카드 상태로 되돌립니다. 카드의 모든 게임이 되돌아갑니다.",
    "Press A to put this game's save back to how it was then.":
        "A 버튼을 누르면 이 게임의 저장 데이터를 그때 상태로 되돌립니다.",
    "Press A to put the shared memory card back to how it was then, for every game on it.":
        "A 버튼을 누르면 공유 메모리 카드를 그때 상태로 되돌립니다. 카드의 모든 게임이 되돌아갑니다.",
    "Restore":
        "되돌리기",
    "Save restored":
        "저장 데이터를 되돌렸습니다",
    "The memory card is as it was on {1}. The save from before is kept among the older saves, so you can go back to it.":
        "메모리 카드가 {1}의 상태가 되었습니다. 되돌리기 전의 저장 데이터는 이전 저장 데이터 목록에 남으므로 다시 돌아갈 수 있습니다.",
    "Save not restored":
        "저장 데이터를 되돌리지 못했습니다",
    "RiftWii could not read that copy.":
        "RiftWii가 그 복사본을 읽지 못했습니다.",
    "That copy is damaged, so your save was not changed.":
        "그 복사본이 손상되어 저장 데이터는 바뀌지 않았습니다.",
    "RiftWii could not keep a copy of the save as it is now, so it was not changed: {1}":
        "RiftWii가 지금의 저장 데이터 복사본을 남기지 못해 저장 데이터는 바뀌지 않았습니다: {1}",
    "RiftWii could not write the memory card: {1}":
        "RiftWii가 메모리 카드에 쓰지 못했습니다: {1}",
    "Memory card full":
        "카드 가득 참",
    "Restore this save?":
        "이 저장 데이터로 되돌릴까요?",
    "Your save goes back to how it was on {1}. Your save as it is now is kept as a copy first, so you can come back to it.":
        "저장 데이터가 {1}의 상태로 되돌아갑니다. 지금의 저장 데이터는 먼저 복사본으로 남으므로 다시 돌아올 수 있습니다.",
    "Every game's save on the shared memory card goes back to how it was on {1}. How they are now is kept as a copy first, so you can come back to them.":
        "공유 메모리 카드에 있는 모든 게임의 저장 데이터가 {1}의 상태로 되돌아갑니다. 지금 상태는 먼저 복사본으로 남으므로 다시 돌아올 수 있습니다.",
    "(before you restored)":
        "(되돌리기 전)",
    "1 save":
        "저장 데이터 1개",
    "{1} saves":
        "저장 데이터 {1}개",
    "RiftWii keeps a copy each time you start the game.":
        "게임을 시작할 때마다 RiftWii가 복사본을 남깁니다.",
    "Bring your Dolphin saves":
        "Dolphin 저장 데이터 가져오기",
    "Copy every save from Dolphin's GC folder in one go.":
        "Dolphin의 GC 폴더에 있는 저장 데이터를 한 번에 모두 복사합니다.",
    "To bring all of Dolphin's saves at once, copy its GC folder (in Dolphin: File > Open User Folder) to {1}.":
        "Dolphin의 저장 데이터를 한꺼번에 가져오려면 GC 폴더(Dolphin의 File > Open User Folder)를 {1}에 복사하세요.",
    "Added: {1}. Already on the card, so skipped: {2}.":
        "추가됨: {1}. 이미 카드에 있어 건너뜀: {2}.",
    "Could not be used: {1}.":
        "사용할 수 없음: {1}.",
    "The memory card is full, so the rest did not fit.":
        "메모리 카드가 가득 차서 나머지는 들어가지 않았습니다.",
    "No saves from Dolphin":
        "Dolphin 저장 데이터 없음",
    "RiftWii found no saves for this memory card in {1}. Copy Dolphin's GC folder there (in Dolphin: File > Open User Folder, then GC): it holds the USA, EUR and JAP folders.":
        "RiftWii가 {1}에서 이 메모리 카드용 저장 데이터를 찾지 못했습니다. Dolphin의 GC 폴더(Dolphin의 File > Open User Folder 안의 GC, USA, EUR, JAP 폴더가 들어 있습니다)를 그곳에 복사하세요.",
    "Bring your Dolphin saves?":
        "Dolphin 저장 데이터를 가져올까요?",
    "RiftWii found {1} files in Dolphin's folder. Their saves are copied to this memory card, and the ones it has already are left alone. The card is kept as a copy first, so Restore an older save can undo it.":
        "RiftWii가 Dolphin 폴더에서 파일 {1}개를 찾았습니다. 그 저장 데이터를 이 메모리 카드에 복사하며, 이미 있는 것은 그대로 둡니다. 먼저 카드의 복사본을 남기므로 '이전 저장 데이터로 되돌리기'로 취소할 수 있습니다.",
    "Bring them":
        "가져오기",
    "Saves not brought":
        "저장 데이터를 가져오지 못함",
    "RiftWii could not keep a copy of the memory card, so it was not changed: {1}":
        "RiftWii가 메모리 카드의 복사본을 남기지 못해 카드는 바뀌지 않았습니다: {1}",
    "Nothing new to add":
        "새로 추가할 것이 없음",
    "Dolphin saves brought":
        "Dolphin 저장 데이터를 가져왔습니다",
    "Some files were left out because there were too many.":
        "파일이 너무 많아 일부는 제외했습니다.",
    "Some files will be left out because there are too many.":
        "파일이 너무 많아 일부는 제외됩니다.",
    "Shared Memory Card":
        "공유 메모리 카드",
    "The shared memory card is made the first time a game that uses it starts: {1}.":
        "공유 메모리 카드는 이를 사용하는 게임을 처음 시작할 때 만들어집니다: {1}.",
    "Memory card":
        "메모리 카드",
    "About this":
        "설명",
    "Save to this game's SD card, a shared SD card, or a real card in slot A (original Wii only).": "이 게임의 SD 카드, 공용 SD 카드 또는 슬롯 A의 실제 카드에 저장합니다(초기 Wii 전용).",
    "Switching copies no saves: they stay on the other card. Move them with Copy to the SD card and Add a save from the SD card on the Saves page. Japanese games have a shared card of their own.":
        "바꿔도 저장 데이터는 복사되지 않고 다른 카드에 남습니다. 저장 페이지의 SD 카드에 복사와 SD 카드에서 저장 데이터 추가로 옮길 수 있습니다. 일본 게임은 별도의 공유 카드를 씁니다.",
    "Switch":
        "바꾸기",
    "Shared":
        "공유",
    "This game's own":
        "이 게임 전용",
    "Adds a .gci save file from {1}.":
        "{1}에서 .gci 저장 파일을 추가합니다.",
    "As a save file for Dolphin":
        "저장 파일로 (Dolphin용)",
    "Copy to the SD card":
        "SD 카드에 복사",
    "Delete":
        "삭제",
    "Delete {1}?":
        "{1}을(를) 삭제할까요?",
    "From this memory card":
        "이 메모리 카드에서",
    "It is gone from the memory card for good. Copy it to the SD card first to keep it.":
        "메모리 카드에서 완전히 사라집니다. 남기려면 먼저 SD 카드에 복사하세요.",
    "Keep it":
        "남기기",
    "Memory card damaged":
        "메모리 카드 손상",
    "Memory card not changed":
        "메모리 카드가 바뀌지 않았습니다",
    "No memory card yet":
        "아직 메모리 카드가 없습니다",
    "No saves on the SD card":
        "SD 카드에 저장 데이터가 없습니다",
    "Press A to add this save to the memory card.":
        "A를 누르면 이 저장 데이터를 메모리 카드에 추가합니다.",
    "Press A to see its saves.":
        "A를 누르면 저장 데이터를 볼 수 있습니다.",
    "Put .gci save files (from Dolphin, Nintendont or another card) in {1}, then try again.":
        ".gci 저장 파일(Dolphin, Nintendont, 다른 카드의 것)을 {1}에 넣고 다시 시도하세요.",
    "Save copied":
        "저장 데이터 복사됨",
    "Save not added":
        "저장 데이터가 추가되지 않았습니다",
    "Save not copied":
        "저장 데이터가 복사되지 않았습니다",
    "Save not deleted":
        "저장 데이터가 삭제되지 않았습니다",
    "This game's memory card is made the first time the game starts: {1}.":
        "이 게임의 메모리 카드는 게임을 처음 시작할 때 만들어집니다: {1}.",
    "This save is damaged: its blocks do not add up. It can only be deleted.":
        "이 저장 데이터는 손상되었습니다: 블록이 맞지 않습니다. 삭제만 할 수 있습니다.",
    "It is {1}.":
        "{1}입니다.",
    "RiftWii cannot read {1}: it is damaged or is not a GameCube memory card.":
        "RiftWii가 {1}을(를) 읽을 수 없습니다. 손상되었거나 게임큐브 메모리 카드가 아닙니다.",
    "RiftWii could not read {1}.":
        "RiftWii가 {1}을(를) 읽지 못했습니다.",
    "RiftWii could not write {1}.":
        "RiftWii가 {1}을(를) 쓰지 못했습니다.",
    "Not made yet":
        "아직 만들어지지 않음",
    "A GameCube game goes in a folder of its own in games, as games/<its ID>/game.iso, on the SD card or USB drive.":
        "게임큐브 게임은 SD 카드나 USB 드라이브의 games 안에 전용 폴더를 만들어 games/<ID>/game.iso로 넣습니다.",
    "Loading speed":
        "로딩 속도",
    "Fast":
        "빠르게",
    "As on a GameCube (slower)":
        "게임큐브처럼 (느림)",
    "480p picture":
        "480p 화면",
    "On (480p)":
        "켬 (480p)",
    "Widescreen":
        "와이드 화면",
    "16:9 isn't available for this game yet.":
        "이 게임에서는 아직 16:9를 사용할 수 없습니다.",
    "Not for this game":
        "이 게임에는 사용 불가",
    "Controls":
        "조작",
    "SD image made":
        "SD 이미지 생성됨",
    "{1} is in sd:/riftwii, and the build in it is turned on: the game gets the image as its SD card.":
        "{1}은(는) sd:/riftwii에 위치하며 해당 빌드가 활성화되어 있습니다. 따라서 게임은 이를 SD 카드로 인식하여 이미지를 불러옵니다.",
    "Remove from the list":
        "목록에서 제거",
    "Add a code build...":
        "코드 빌드 추가...",
    "..  (up a folder)":
        ".. (상위 폴더로)",
    "Pick":
        "선택",
    "Nothing here":
        "여기에 아무것도 없음",
    "Add a code build":
        "코드 빌드 추가",
    "Achievement unlocked: License Enthusiast":
        "업적 달성: 라이선스 열광적인 팬",
    "Congratulations! You read all 5,644 words of the GNU GPL, version 3. Are you really that bored? Respect to the developers whose work RiftWii builds on: every one of you is credited above. The GPL is there to protect people who share their code, not to be waved around only when it's handy for picking a fight. Your reward: absolutely nothing, as the license says (\"WITHOUT ANY WARRANTY\").":
        "축하합니다! GNU GPL 버전 3의 5,644개 단어를 모두 읽으셨군요. 정말 그렇게 할 일이 없으셨나요? RiftWii의 기반이 된 소프트웨어를 개발한 분들께 경의를 표합니다. 모든 개발자의 이름은 위에 명시되어 있습니다. GPL은 코드를 공유하는 사람들을 보호하기 위해 존재하는 것이지, 단지 누군가와 시비를 걸기 편할 때만 내세우라고 있는 것이 아닙니다. 당신이 받을 보상은? 라이선스에 명시된 대로 '전혀 없습니다' (\"어떠한 보증도 없음\").",
    "Fair enough":
        "알겠음",
    "Only a build in a folder can go into an image.":
        "폴더 내의 빌드만 이미지에 포함될 수 있습니다.",
    "The build cannot go into an image: {1}.":
        "빌드를 이미지로 만들 수 없습니다: {1}.",
    "The image needs {1} on the SD card and {2} is free. Make room (or use a bigger card) and try again.":
        "이미지를 저장하려면 SD 카드에 {1}의 공간이 필요하지만, 현재 {2}만 비어 있습니다. 공간을 확보하거나 더 큰 용량의 카드를 사용하여 다시 시도해 주세요.",
    "Cannot replace {1}.":
        "{1}을(를) 대체할 수 없습니다.",
    "{1} has folders too deep to copy.":
        "{1}에는 복사하기에는 경로가 너무 깊은 폴더가 포함되어 있습니다.",
    "Cannot read sd:{1}.":
        "sd:{1}을 읽을 수 없습니다.",
    "The build has more than {1} files.":
        "해당 빌드에는 {1}개 이상의 파일이 포함되어 있습니다.",
    "Waiting for a cover download to finish...":
        "커버 다운로드가 끝나기를 기다리는 중...",
    "Waiting for a box art download to finish...":
        "박스 아트 다운로드가 끝나기를 기다리는 중...",
    "Stopping the theme download...":
        "테마 다운로드를 중지하는 중...",
    "Waiting for the update check to finish...":
        "업데이트 확인이 끝나기를 기다리는 중...",
    "Disc Channel":
        "디스크 채널",
    "Would you like the Disc Channel to appear on the home screen?":
        "홈 화면에 디스크 채널을 표시할까요?",
    "Yes":
        "예",
    "No":
        "아니요",
    "The Wii Menu's font needs hardware access or a d2x cIOS, and neither worked this time, so RiftWii's font is used. Start RiftWii from an up to date Homebrew Channel or the RiftWii channel (version 9).":
        "Wii 메뉴 글꼴을 쓰려면 하드웨어 접근 권한이나 d2x cIOS가 필요한데, 이번에는 둘 다 작동하지 않아 RiftWii 글꼴을 사용합니다. 최신 홈브류 채널이나 RiftWii 채널(버전 9)에서 RiftWii를 실행하세요.",
    "A to Z":
        "가나다순",
    "Change":
        "변경",
    "Check each cIOS":
        "각 cIOS 확인",
    "Check each cIOS?":
        "각 cIOS를 확인할까요?",
    "Checking the USB ports":
        "USB 포트 확인 중",
    "Downloaded: still {1} cheats, the list was already the latest.":
        "다운로드 완료: 치트는 그대로 {1}개입니다. 이미 최신 목록이었습니다.",
    "Downloaded: {1} cheats now ({2} before).":
        "다운로드 완료: 이제 치트 {1}개 (이전 {2}개).",
    "Front":
        "앞쪽",
    "GameCube rumble":
        "게임큐브 진동",
    "Games from":
        "게임 위치",
    "Games from the SD card or a USB drive run on a d2x cIOS, not on the menu's IOS 58. RiftWii restarts, asks each IOS whether it sees the adapter where it is plugged in now, and shows the answer on Home. Then send a problem report.":
        "SD 카드나 USB 드라이브의 게임은 메뉴의 IOS 58이 아닌 d2x cIOS에서 실행됩니다. RiftWii가 다시 시작되어 각 IOS가 지금 꽂힌 위치의 어댑터를 인식하는지 확인하고, 결과를 홈에 표시합니다. 그런 다음 문제 보고서를 보내세요.",
    "Gets the latest cheats from the GeckoCodes archive. Your own cheats and values stay.":
        "GeckoCodes 보관소에서 최신 치트를 가져옵니다. 직접 추가한 치트와 값은 그대로 유지됩니다.",
    "Getting a USB drive working":
        "USB 드라이브 사용 준비",
    "Help":
        "도움말",
    "Home order":
        "홈 정렬 순서",
    "Home starts on":
        "홈 시작 위치",
    "Home starts on: {1}":
        "홈 시작 위치: {1}",
    "First page":
        "첫 페이지",
    "Last game":
        "마지막 게임",
    "Its values":
        "값",
    "Its values could not be found in the file.":
        "파일에서 값을 찾을 수 없습니다.",
    "Last played":
        "최근 플레이순",
    "Most played":
        "많이 플레이한 순",
    "Play":
        "플레이",
    "Play history":
        "플레이 기록",
    "Scan the code for the guide.":
        "코드를 스캔하면 가이드를 볼 수 있습니다.",
    "Set values":
        "값 설정",
    "Test switches are on":
        "테스트 스위치가 켜져 있음",
    "Test switches cleared: games start with all of RiftWii's fixes again.":
        "테스트 스위치를 지웠습니다. 게임이 다시 RiftWii의 모든 수정 사항과 함께 실행됩니다.",
    "The cheat has no notes about its values: its author's page may say what they are.":
        "이 치트에는 값에 대한 설명이 없습니다. 제작자의 페이지에 설명이 있을 수 있습니다.",
    "The menu restarts to show it when you leave Settings.":
        "설정을 나가면 메뉴가 다시 시작되어 적용됩니다.",
    "Your order":
        "내 순서",
    "Let go of A: put it down   At a side: turn the page":
        "A 버튼 떼기: 내려놓기   가장자리: 페이지 넘기기",
    "D-pad: move   A: put it down   B: put it back":
        "십자 버튼: 이동   A: 내려놓기   B: 되돌리기",
    "1: view   2: settings   -/+: pages   B+A: move":
        "1: 보기   2: 설정   -/+: 페이지   B+A: 이동",
    "1: view  2: settings  B: A-Z  B+A: move":
        "1: 보기  2: 설정  B: 가나다순  B+A: 이동",
    "1: view   2: settings   -/+: pages":
        "1: 보기   2: 설정   -/+: 페이지",
    "The values were not saved: {1}":
        "값이 저장되지 않았습니다: {1}",
    "This cheat has values to fill in (the X's): press A to set them.":
        "이 치트에는 입력할 값(X 부분)이 있습니다. A를 눌러 설정하세요.",
    "This is the font on screen now.":
        "현재 화면에 표시된 글꼴입니다.",
    "This is the theme on screen now.":
        "현재 화면에 적용된 테마입니다.",
    "USB drive help":
        "USB 드라이브 도움말",
    "Values of {1}: {2}. Press A to change them.":
        "{1}의 값: {2}. A를 눌러 변경하세요.",
    "What's new":
        "새로운 기능",
    "What's new in RiftWii {1}":
        "RiftWii {1}의 새로운 기능",
    "Which USB port is the adapter plugged into?":
        "어댑터가 어느 USB 포트에 꽂혀 있나요?",
    "Which port?":
        "어느 포트인가요?",
    "USB controllers": "USB 컨트롤러",
    "USB controllers: working": "USB 컨트롤러: 작동 중",
    "USB input devices":
        "USB 입력 장치",
    "Wii Remote rumble":
        "Wii 리모컨 진동",
    "{1}: {2} ({3} digits)":
        "{1}: {2} ({3}자리)",
    "{1}: {2}. It is on.":
        "{1}: {2}. 켜져 있습니다.",
    "Your cIOS is out of date":
        "cIOS가 오래되었습니다",
    "IOS{1} is {2}. You're on an out-of-date cIOS, and this makes it harder to find out which bugs are causing what, so please update to the latest cIOS (d2x v11 beta3). Follow this guide: {3}":
        "IOS{1}은(는) {2}입니다. 오래된 cIOS를 쓰면 어떤 버그가 무엇 때문에 생기는지 알아내기 어려우므로 최신 cIOS(d2x v11 beta3)로 업데이트하세요. 이 가이드를 따르세요: {3}",
    "No cheat file yet, and the network is not up. Check the Wii's Internet settings, then choose Download.":
        "아직 치트 파일이 없고 네트워크도 연결되지 않았습니다. Wii의 인터넷 설정을 확인한 뒤 다운로드를 선택하세요.",
    "This cIOS can't start games":
        "이 cIOS로는 게임을 실행할 수 없습니다",
    "The build has too many files to make an image of here (out of memory).":
        "빌드의 파일이 너무 많아 여기서 이미지를 만들 수 없습니다(메모리 부족).",
    "Turns off the clock on Home.":
        "홈 화면의 시계를 끕니다.",
    "Nothing o'clock. The clock stays.":
        "지금은 '아무것도 아닌' 시. 시계는 그대로입니다.",
    "USA":
        "미국",
    "Europe":
        "유럽",
    "Japan":
        "일본",
    "Korea":
        "한국",
    "Taiwan":
        "대만",
    "Not played yet":
        "아직 플레이하지 않음",
    "Played once":
        "1회 플레이",
    "Played {1} times":
        "{1}회 플레이",
    "Recent":
        "최근",
    "Update the RiftWii channel":
        "RiftWii 채널을 업데이트하세요",
    "Your RiftWii channel on the Wii Menu is version {1}, and this RiftWii needs version {2}: it shows each step while it starts, and an error instead of freezing. RiftWii can't be used until the channel is updated.":
        "Wii 메뉴의 RiftWii 채널은 버전 {1}이며, 이 RiftWii에는 버전 {2}이 필요합니다. 시작하는 동안 각 단계를 보여 주고, 멈추는 대신 오류를 표시합니다. 채널을 업데이트할 때까지 RiftWii를 사용할 수 없습니다.",
    "The installer opens, then brings you back here.":
        "설치 프로그램이 열린 다음 여기로 돌아옵니다.",
    "RiftWii can't update it from here: {1}.":
        "RiftWii에서 업데이트할 수 없습니다: {1}.",
    "Update now":
        "지금 업데이트",
    "Check again":
        "다시 확인",
    "Exit RiftWii":
        "RiftWii 종료",
    "The RiftWii channel needs updating. Its new installer is still downloading; RiftWii asks you to install it at the next start.":
        "RiftWii 채널을 업데이트해야 합니다. 새 설치 프로그램을 아직 내려받는 중이며, 다음에 시작할 때 설치하라고 안내합니다.",
    "Reset all settings":
        "모든 설정 초기화",
    "Reset":
        "초기화",
    "Reset all settings?":
        "모든 설정을 초기화할까요?",
    "This game's data was removed from the Wii, so it can't start.":
        "이 게임의 데이터가 Wii에서 삭제되어 시작할 수 없습니다.",
    "Install WAD files":
        "WAD 파일 설치",
    "{1} found":
        "{1}개",
    "Installs the .wad files in the wad folder of the SD card into the emulated NAND where USB Loader GX keeps its channels, and lists them on Home. The Wii itself is not changed.":
        "SD 카드의 wad 폴더에 있는 .wad 파일을 USB Loader GX가 채널을 두는 에뮬레이트 NAND에 설치하고 홈에 표시합니다. Wii 본체는 바뀌지 않습니다.",
    "No .wad files in the wad folder of the SD card.":
        "SD 카드의 wad 폴더에 .wad 파일이 없습니다.",
    "Install {1} WAD file(s) into {2}? The Wii itself is not changed.":
        "WAD 파일 {1}개를 {2}에 설치할까요? Wii 본체는 바뀌지 않습니다.",
    "Install":
        "설치",
    "Installing WAD files":
        "WAD 파일 설치 중",
    "{1} of {2}: {3}":
        "{2}개 중 {1}번째: {3}",
    "Installed {1} of {2}. They are on Home now.":
        "{2}개 중 {1}개를 설치했습니다. 이제 홈에 있습니다.",
    "Not installed: {1}. The reasons are in sd:/riftwii/session.log.":
        "설치되지 않음: {1}. 이유는 sd:/riftwii/session.log에 있습니다.",
    "The emulated NAND folder can't be used: {1}":
        "에뮬레이트 NAND 폴더를 사용할 수 없습니다: {1}",
    "Wii channels":
        "Wii 채널",
    "Memory for RiftWii's extras":
        "RiftWii 추가 기능이 쓰는 메모리",
    "about {1} KB":
        "약 {1} KB",
    "(a lot)":
        "(많음)",
    "RVZ and mods":
        "RVZ와 모드",
    "mods":
        "모드",
    "saves on the card":
        "카드의 저장 데이터",
    "SD card for the game":
        "게임용 SD 카드",
    "crash recorder":
        "충돌 기록",
    "screenshots":
        "스크린샷",
    "About this game":
        "이 게임에 대해",
    "Wii Remote":
        "Wii 리모컨",
    "Nunchuk":
        "눈차크",
    "Wii U Pro Controller":
        "Wii U 프로 컨트롤러",
    "Classic Controller":
        "클래식 컨트롤러",
    "GameCube controller":
        "게임큐브 컨트롤러",
    "Balance Board":
        "밸런스 Wii 보드",
    "Wii MotionPlus":
        "Wii 모션플러스",
    "Wii Wheel":
        "Wii 핸들",
    "Wii Zapper":
        "Wii 재퍼",
    "Microphone (Wii Speak)":
        "마이크 (Wii 스피크)",
    "USB keyboard":
        "USB 키보드",
    "Nintendo DS":
        "닌텐도 DS",
    "Guitar":
        "기타",
    "Drums":
        "드럼",
    "Dance mat":
        "댄스 매트",
    "uDraw tablet":
        "uDraw 태블릿",
    "January":
        "1월",
    "February":
        "2월",
    "March":
        "3월",
    "April":
        "4월",
    "May":
        "5월",
    "June":
        "6월",
    "July":
        "7월",
    "August":
        "8월",
    "September":
        "9월",
    "October":
        "10월",
    "November":
        "11월",
    "December":
        "12월",
    "{1} {2}, {3}":
        "{3}년 {1} {2}일",
    "Downloading game details":
        "게임 정보 다운로드 중",
    "No game details":
        "게임 정보 없음",
    "Could not download them: {1}":
        "다운로드할 수 없습니다: {1}",
    "Reading game details...":
        "게임 정보 읽는 중...",
    "Once for all your games: next time they open at once.":
        "모든 게임의 정보를 한 번에 읽습니다. 다음부터는 바로 열립니다.",
    "No details for this game":
        "이 게임의 정보가 없습니다",
    "GameTDB's database does not list {1}.":
        "GameTDB 데이터베이스에 {1}이(가) 없습니다.",
    "Could not read them: {1}":
        "읽을 수 없습니다: {1}",
    "No game details yet":
        "아직 게임 정보가 없습니다",
    "Download game details?":
        "게임 정보를 다운로드할까요?",
    "They come from GameTDB's database of every Wii game: about 3 MB, kept on the SD card. Download it now?":
        "GameTDB의 모든 Wii 게임 데이터베이스에서 가져옵니다. 약 3 MB이며 SD 카드에 저장됩니다. 지금 다운로드할까요?",
    "Players":
        "플레이 인원",
    "1 player":
        "1명",
    "1 to {1} players":
        "1~{1}명",
    "Needed to play":
        "플레이에 필요",
    "Also works with":
        "이것도 사용 가능",
    "Connected":
        "연결됨",
    "Not connected":
        "연결 안 됨",
    "Story":
        "스토리",
    "Game details of {1}":
        "{1} 게임 정보",
    "From GameTDB, the database of Wii games its community keeps.":
        "커뮤니티가 관리하는 Wii 게임 데이터베이스 GameTDB에서 가져왔습니다.",
    "Select":
        "선택",
    "Controllers":
        "컨트롤러",
    "Game settings":
        "게임 설정",
    "Mods on: {1}":
        "켜진 MOD: {1}",
    "{1} changed":
        "{1}개 변경",
    "About":
        "정보",
    "Drives":
        "드라이브",
    "Home":
        "홈",
    "Options":
        "옵션",
    "Released":
        "발매일",
    "Genre":
        "장르",
    "Made by":
        "제작",
    "Developer":
        "개발",
    "Publisher":
        "유통",
    "Up to {1} players":
        "최대 {1}명",
    "Pages at the sides":
        "양옆 페이지",
    "Could not save the tiles to the SD card.":
        "타일을 SD 카드에 저장할 수 없습니다.",
    "The tile needs a name.":
        "타일 이름이 필요합니다.",
    "This game has {1} tiles already, as many as it can have.":
        "이 게임에는 이미 타일이 {1}개 있어 더 만들 수 없습니다.",
    "Home has {1} extra tiles already, as many as it can have.":
        "홈에 이미 추가 타일이 {1}개 있어 더 만들 수 없습니다.",
    "This game has no ID to keep its tile under.":
        "이 게임에는 타일을 저장할 ID가 없습니다.",
    "Could not save the tile's mods to the SD card.":
        "타일의 MOD를 SD 카드에 저장할 수 없습니다.",
    "This tile is not on the list any more.":
        "이 타일은 더 이상 목록에 없습니다.",
    "Shift":
        "Shift",
    "Make a Home tile with these mods...":
        "이 MOD로 홈 타일 만들기...",
    "Rename this tile...":
        "이 타일 이름 바꾸기...",
    "GameTDB entry": "GameTDB 항목",
    "Current entry": "현재 항목",
    "Type an ID": "ID 입력",
    "Use the tile's name to look for a match.": "타일 이름으로 맞는 항목을 찾습니다.",
    "Use the tile's name to look for a match. Now: {1}": "타일 이름으로 맞는 항목을 찾습니다. 지금: {1}",
    "Enter six letters or numbers.": "영문자나 숫자 6자를 입력하세요.",
    "This ID is not in the GameTDB data on the SD card.": "SD 카드의 GameTDB 데이터에 이 ID가 없습니다.",
    "Remove this tile from Home":
        "홈에서 이 타일 제거",
    "Puts this game on Home again as a tile of its own, which starts it with the mods and settings set here.":
        "이 게임을 별도의 타일로 홈에 하나 더 놓습니다. 그 타일은 여기서 고른 MOD와 설정으로 게임을 시작합니다.",
    "This page is the \"{1}\" tile's: what is changed here is changed for it only.":
        "이 페이지는 \"{1}\" 타일의 페이지입니다. 여기서 바꾼 것은 이 타일에만 적용됩니다.",
    "Takes the \"{1}\" tile off Home. The game and its mods stay.":
        "\"{1}\" 타일을 홈에서 제거합니다. 게임과 MOD는 그대로 남습니다.",
    "Rename the tile":
        "타일 이름 바꾸기",
    "Name the new tile":
        "새 타일 이름",
    "Renamed \"{1}\".":
        "이름을 \"{1}\"(으)로 바꿨습니다.",
    "\"{1}\" is on Home now: its tile starts the game with these mods. Its own picture can go in sd:/riftwii/profiles/{2}.png.":
        "\"{1}\" 타일이 홈에 생겼습니다. 이 타일은 이 MOD로 게임을 시작합니다. 전용 그림은 sd:/riftwii/profiles/{2}.png에 넣을 수 있습니다.",
    "Remove this tile?":
        "이 타일을 제거할까요?",
    "\"{1}\" goes from Home, with its own mods and settings, and its picture in sd:/riftwii/profiles if it has one. The game and its mods stay.":
        "\"{1}\" 타일이 자체 MOD와 설정, 그리고 sd:/riftwii/profiles의 그림(있다면)과 함께 홈에서 사라집니다. 게임과 MOD는 그대로 남습니다.",
    "Removed \"{1}\". This page is the game's own again.":
        "\"{1}\" 타일을 제거했습니다. 이 페이지는 다시 게임 자체의 페이지입니다.",
    "The game did not start: {1}":
        "게임이 시작되지 않았습니다: {1}",
    "A part of RiftWii is missing (the {1} add-on). Update RiftWii again.":
        "RiftWii의 일부({1} 애드온)가 없습니다. RiftWii를 다시 업데이트해 주세요.",
    "A part of RiftWii is damaged (the {1} add-on). Update RiftWii again.":
        "RiftWii의 일부({1} 애드온)가 손상되었습니다. RiftWii를 다시 업데이트해 주세요.",
    "A part of RiftWii couldn't be used (the {1} add-on). Update RiftWii again.":
        "RiftWii의 일부({1} 애드온)를 사용할 수 없었습니다. RiftWii를 다시 업데이트해 주세요.",
    "The {1} add-on is from a different RiftWii ({2}, this one is {3}). Update RiftWii again.":
        "{1} 애드온은 다른 RiftWii의 것입니다({2}, 이 RiftWii는 {3}). RiftWii를 다시 업데이트해 주세요.",
    "There was not enough memory for the {1} add-on. Restart RiftWii and try again.":
        "{1} 애드온에 필요한 메모리가 부족했습니다. RiftWii를 다시 시작한 뒤 다시 시도해 주세요.",
    "The {1} add-on did not start. Send a problem report so this can be fixed.":
        "{1} 애드온이 시작되지 않았습니다. 이 문제가 해결될 수 있도록 오류 보고서를 보내주세요.",
    "Sharper picture":
        "더 선명한 화면",
    "Off (as made)":
        "끔 (원래대로)",
    "Turns off the soft blur some games add.":
        "일부 게임이 더하는 부드러운 흐림을 끕니다.",
    "Game speed":
        "게임 속도",
    "Smoother (60 Hz)":
        "더 부드럽게 (60 Hz)",
    "As made (50 Hz)":
        "원래대로 (50 Hz)",
    "There is not enough memory to copy this card. Nothing was copied.": "이 카드를 복사할 메모리가 부족합니다. 아무것도 복사하지 않았습니다.",
}

# French, a table of its own (msgid: text), from MidyGamy's translation
# (pull request 22). A msgid missing here shows in English.
FR = {
    "This GameCube file changed or cannot be read. Use Settings > Drives > Look for games again.":
        "Le fichier GameCube a changé ou est illisible. Utilisez Paramètres > Supports > Rechercher à nouveau les jeux.",
    "Player numbers": "Numéros des joueurs",
    "Player {1}": "Joueur {1}",
    "Assign": "Attribuer",
    "Wii Remote + Classic Controller": "Télécommande Wii + manette classique",
    "Player numbers need registered controllers. Pair them with SYNC first.": "Les numéros de joueur nécessitent des manettes enregistrées. Synchronisez-les d’abord avec SYNC.",
    "Choose Assign, then press a controller button.": "Choisissez Attribuer, puis appuyez sur un bouton de la manette.",
    "Wii games use these numbers. The menu keeps its current numbers.": "Les jeux Wii utilisent ces numéros. Le menu conserve ses numéros actuels.",
    "Pair this controller with SYNC first.": "Synchronisez d’abord cette manette avec SYNC.",
    "Press any button on the controller for Player {1}.": "Appuyez sur un bouton de la manette du joueur {1}.",
    "Layout": "Disposition",
    "Choose": "Choisir",
    "Y: view  Z: settings  L/R: pages": "Y: vue  Z: options  L/R: pages",
    "All games":
        "Tous les jeux",
    "Recently played":
        "Joués récemment",
    "No game on these drives was played from RiftWii yet. Press 1 for all games.":
        "Aucun jeu sur ces stockages n'a encore été lancé depuis RiftWii. Appuyez sur 1 pour voir tous les jeux.",
    "{1}/{2}":
        "{2}/{1}",
    "Played once, on {1}":
        "Joué 1 fois, le {1}",
    "Played {1} times, last on {2}":
        "Joué {1} fois, la dernière fois le {2}",
    "1: view   2: settings   -/+: pages   B: A to Z":
        "1 : vue   2 : paramètres   -/+ : pages   B : A à Z",
    "Page {1} of {2}":
        "Page {1} sur {2}",
    "{1}: no games in /wbfs or /games":
        "{1} : aucun jeu dans /wbfs ou /games",
    "SD: no card":
        "SD : aucune carte",
    "No d2x cIOS in 249-251: games cannot boot yet":
        "Aucun cIOS d2x dans 249-251 : les jeux ne peuvent pas encore démarrer",
    "No games found (usb:/wbfs, usb:/games, sd:/wbfs, sd:/games)":
        "Aucun jeu trouvé (usb:/wbfs, usb:/games, sd:/wbfs, sd:/games)",
    "No games found (usb:/wbfs, usb:/games)":
        "Aucun jeu trouvé (usb:/wbfs, usb:/games)",
    "No games found (sd:/wbfs, sd:/games)":
        "Aucun jeu trouvé (sd:/wbfs, sd:/games)",
    "No games found":
        "Aucun jeu trouvé",
    "Reading the SD card...":
        "Lecture de la carte SD...",
    "Reading the USB drive... (a big drive takes a moment)":
        "Lecture du stockage USB... (un grand stockage peut prendre un moment)",
    "{1} opens once RiftWii has finished reading the drives.":
        "{1} s'ouvrira une fois que RiftWii aura fini de lire les stockages.",
    "{1} opens once RiftWii has finished reading the SD card.":
        "{1} s'ouvrira une fois que RiftWii aura fini de lire la carte SD.",
    "Mod settings open after the scan. Play checks for mods and skips the rest of the game list.":
        "Les réglages des mods s'ouvrent après la lecture. Jouer recherche les mods et passe le reste de la liste des jeux.",
    "Checking for mods before play...":
        "Recherche de mods avant de jouer...",
    "RiftWii is still reading the drives.":
        "RiftWii est encore en train de lire les stockages.",
    "Go back to Home and open this again once your games are shown.":
        "Revenez à l'Accueil et rouvrez cette page une fois vos jeux affichés.",
    "Waiting for RiftWii to finish reading the drives...":
        "En attente que RiftWii finisse de lire les stockages...",
    "Reading the disc...":
        "Lecture du disque...",
    "scan failed":
        "échec de l'analyse",
    "(the menu runs under IOS {1}; USB drives need a base-58 cIOS for that, or set the menu IOS back to 58)":
        "(le menu fonctionne sous l'IOS {1}; les stockage USB nécessitent un cIOS base-58 pour cela, ou remettez l'IOS du menu sur 58)",
    "(after the failed launch RiftWii came back under IOS {1}, which cannot read the drive here; start RiftWii again from the Homebrew Channel)":
        "(après l'échec du lancement, RiftWii est revenu sous l'IOS {1}, qui ne peut pas lire le stockage ici; relancez RiftWii depuis la Chaîne Homebrew)",
    "No disc in the drive":
        "Aucun disque dans le lecteur",
    "Disc drive":
        "Lecteur de disque",
    "USB drive":
        "Stockage USB",
    "SD card":
        "Carte SD",
    "Sun":
        "Dim",
    "Mon":
        "Lun",
    "Tue":
        "Mar",
    "Wed":
        "Mer",
    "Thu":
        "Jeu",
    "Fri":
        "Ven",
    "Sat":
        "Sam",
    "{1}:{2} AM":
        "{3}:{2}",
    "{1}:{2} PM":
        "{3}:{2}",
    "{1} {2}/{3}":
        "{1} {3}/{2}",
    "MODS":
        "MODS",
    "Back":
        "Retour",
    "Start":
        "Démarrer",
    "Saves":
        "Sauvegardes",
    "On the Wii":
        "Sur la Wii",
    "SD, from Wii save":
        "SD, depuis sauvegarde Wii",
    "SD, fresh start":
        "SD, sauvegarde vierge",
    "SD, emulated NAND":
        "SD, NAND émulée",
    "Kept by the pack":
        "Géré par le pack",
    "This pack keeps its own saves. Turn it off to choose here.":
        "Ce pack gère ses propres sauvegardes. Désactivez-le pour choisir ici.",
    "Saves go to the SD card, starting from the Wii's save.":
        "Les sauvegardes vont sur la carte SD, en partant de la sauvegarde Wii.",
    "Saves go to the SD card, starting fresh.":
        "Les sauvegardes vont sur la carte SD, sauvegarde vierge.",
    "Saves go to {1}, shared with other loaders.":
        "Les sauvegardes vont dans {1}, partagées avec d'autres loaders.",
    "{1} can't hold saves: use a short folder on the SD card or the USB drive.":
        "{1} ne peut pas recevoir les sauvegardes : utilisez un dossier court de la carte SD ou du disque USB.",
    "Saves stay on the Wii, as usual.":
        "Les sauvegardes restent sur la Wii, comme d'habitude.",
    "Broken":
        "Endommagé",
    "On":
        "Activé",
    "Off":
        "Désactivé",
    "Mods":
        "Mods",
    "None":
        "Aucun",
    "{1} switched on":
        "{1} activé(s)",
    "On: {1}":
        "Activé : {1}",
    "No mods for this game.":
        "Aucun mod pour ce jeu.",
    "1 mod pack for this game. Press A to turn it on.":
        "1 pack de mod pour ce jeu. Appuyez sur A pour l'activer.",
    "{1} mod packs for this game. Press A to turn them on.":
        "{1} packs de mods pour ce jeu. Appuyez sur A pour les activer.",
    "No mods on the SD card":
        "Aucun mod sur la carte SD",
    "No mods for this game":
        "Aucun mod pour ce jeu",
    "1 XML file is for another game":
        "1 fichier XML est destiné à un autre jeu",
    "{1} XML files are for other games":
        "{1} fichiers XML sont destinés à d'autres jeux",
    "Package scan failed; go back and try again":
        "Échec de l'analyse des fichiers; revenez en arrière et réessayez",
    "This XML cannot be read; the error is listed under it.":
        "Ce fichier XML ne peut pas être lu; l'erreur est indiquée ci-dessous.",
    "This XML cannot be read; fix it on the card and come back.":
        "Ce fichier XML ne peut pas être lu; corrigez-le sur la carte et réessayez.",
    "This pack cannot be turned on.":
        "Ce pack ne peut pas être activé.",
    "Off. A turns it on.":
        "Désactivé. A permet de l'activer.",
    "Off. A turns it on and shows its setting.":
        "Désactivé. Le bouton A l'active et affiche son paramètre.",
    "Off. A turns it on and shows its {1} settings.":
        "Désactivé. Le bouton A l'active et affiche ses {1} paramètres.",
    "On. It applies as a whole.":
        "Activé. S'applique dans son ensemble.",
    "On, but nothing chosen yet: pick its settings below.":
        "Activé, mais rien n'est choisi : sélectionnez ses paramètres ci-dessous.",
    "On, {1} of {2} settings chosen.":
        "Activé, {1} sur {2} paramètres choisis.",
    "No game is selected; go back and pick one.":
        "Aucun jeu n'est sélectionné; revenez en arrière et choisissez-en un.",
    "Preparing the mods...":
        "Préparation des mods...",
    "Cheats":
        "Codes de triche",
    "Picture width":
        "Largeur d'image",
    "Deflicker":
        "Anti-scintillement",
    "Black borders":
        "Bandes noires",
    "Region video fix":
        "Correction de la région vidéo",
    "Framebuffer":
        "Tampon d'image",
    "704 pixels":
        "704 pixels",
    "720 pixels (full)":
        "720 pixels (complet)",
    "Game's own":
        "Celui du jeu",
    "Off (sharp)":
        "Désactivé (net)",
    "Low":
        "Faible",
    "Medium":
        "Moyen",
    "High":
        "Élevé",
    "Remove":
        "Supprimer",
    "Keep":
        "Conserver",
    "Remove all (experimental)":
        "Tout supprimer (expérimental)",
    "Remove all":
        "Tout supprimer",
    "Default ({1})":
        "Par défaut ({1})",
    "On, none picked":
        "Activé, aucun sélectionné",
    "On, {1} picked":
        "Activé, {1} sélectionné(s)",
    "Remove stretches the picture over the bars at the sides. Remove all also stretches it over the bars at the top and bottom: experimental, some games show a broken picture or crash with it.":
        "\"Supprimer\" étire l'image sur les bandes latérales. \"Tout supprimer\" l'étire aussi en haut et en bas : expérimental, certains jeux peuvent afficher une image déformée ou planter.",
    "Last time, this game left black borders on all sides.":
        "La dernière fois, ce jeu a laissé des bandes noires de tous les côtés.",
    "Last time, this game left black borders at the sides.":
        "La dernière fois, ce jeu a laissé des bandes noires sur les côtés.",
    "Last time, this game left black borders at the top and bottom.":
        "La dernière fois, ce jeu a laissé des bandes noires en haut et en bas.",
    "Last time, this game filled the whole screen.":
        "La dernière fois, ce jeu a rempli tout l'écran.",
    "Use cheats":
        "Utiliser les codes de triche",
    "Get the latest cheats":
        "Obtenir les derniers codes de triche",
    "Download cheats":
        "Télécharger les codes de triche",
    "Download":
        "Télécharger",
    "Edit first":
        "Éditer d'abord",
    "The cheats are in {1}. Edit it on a computer to add your own.":
        "Les codes sont dans {1}. Modifiez ce fichier sur un ordinateur pour ajouter les vôtres.",
    "Downloading cheats...":
        "Téléchargement des codes de triche...",
    "{1} cheats. Turn on the ones you want.":
        "{1} codes de triche. Activez ceux que vous souhaitez.",
    "Cheats from GameHacking.org":
        "Codes de GameHacking.org",
    "{1} cheats from GameHacking.org, as the RiiConnect24 archive had none or could not be reached. Turn on the ones you want.":
        "{1} codes de triche de GameHacking.org, car l'archive de RiiConnect24 n'en avait pas ou était indisponible. Activez ceux que vous souhaitez.",
    "Could not download cheats: {1}":
        "Impossible de télécharger les codes de triche : {1}",
    "No cheats found online for this game.":
        "Aucun code de triche trouvé en ligne pour ce jeu.",
    "Cheats are only applied when this is On.":
        "Les codes de triche ne s'appliquent que si cette option est activée.",
    "No game is selected.":
        "Aucun jeu sélectionné.",
    "No cheat file yet. Choose Download to get one.":
        "Aucun fichier de triche. Choisissez Télécharger pour en obtenir un.",
    "No cheat file at {1}":
        "Aucun fichier de triche dans {1}",
    "The cheat file has no cheats in it: {1}":
        "Le fichier ne contient aucun code de triche : {1}",
    "The cheat file only has cheats for other versions of this game.":
        "Le fichier ne contient que des codes de triche pour d'autres versions de ce jeu.",
    "Settings":
        "Paramètres",
    "Language":
        "Langue",
    "Wii: {1}":
        "Wii : {1}",
    "Download missing covers":
        "Télécharger les jaquettes manquantes",
    "Missing covers will be downloaded when you go back to Home.":
        "Les jaquettes manquantes seront téléchargées au retour à l'accueil.",
    "Download all 3D covers":
        "Télécharger toutes les jaquettes 3D",
    "Downloads a 3D cover for every game.":
        "Télécharge une jaquette 3D pour chaque jeu.",
    "3D covers for every game will be downloaded when you go back to Home.":
        "Les jaquettes 3D de tous les jeux seront téléchargées au retour à l'accueil.",
    "Getting 3D covers: {1} of {2}":
        "Téléchargement des jaquettes 3D : {1} sur {2}",
    "3D covers are downloaded for every game GameTDB has one for.":
        "Les jaquettes 3D de tous les jeux qui en ont une sur GameTDB sont téléchargées.",
    "3D covers stopped: the SD card could not save one. Check that it has free space.":
        "Jaquettes 3D arrêtées : la carte SD n'a pas pu en enregistrer une. Vérifiez qu'elle a de l'espace libre.",
    "{1} 3D covers downloaded; {2} got no answer. Press Download all 3D covers again later.":
        "{1} jaquettes 3D téléchargées ; {2} sans réponse. Appuyez de nouveau sur Télécharger toutes les jaquettes 3D plus tard.",
    "Update":
        "Mettre à jour",
    "Menu IOS":
        "IOS du menu",
    "Menu IOS: IOS 58 (no d2x cIOS found)":
        "IOS du menu : IOS 58 (aucun cIOS d2x trouvé)",
    "Find network packs (RiiFS)":
        "Trouver les packs réseau (RiiFS)",
    "Copy network packs again":
        "Recopier les packs réseau",
    "Resync":
        "Ressynchroniser",
    "Look for games again":
        "Rechercher à nouveau les jeux",
    "Rescan":
        "Réanalyser",
    "Exit":
        "Quitter",
    "Game names follow the language when they are downloaded.":
        "Les noms des jeux suivent la langue sélectionnée lors de leur téléchargement.",
    "Downloading game names...":
        "Téléchargement des noms de jeux...",
    "Game names updated.":
        "Noms de jeux mis à jour.",
    "Could not download game names: {1}":
        "Impossible de télécharger les noms de jeux : {1}",
    "Cannot write sd:/riftwii/settings.txt":
        "Écriture impossible dans sd:/riftwii/settings.txt",
    "Cannot write sd:/riftwii/menu_ios.txt":
        "Écriture impossible dans sd:/riftwii/menu_ios.txt",
    "The menu runs under the Homebrew Channel's IOS (the default).":
        "Le menu s'exécute sous l'IOS de la Chaîne Homebrew (par défaut).",
    "The menu and every game run under cIOS {1}, so a cIOS with fakemote makes USB DS3/DS4 pads work as Wii Remotes. USB drives in the menu need a base-58 cIOS.":
        "Le menu et chaque jeu tournent sous le cIOS {1}. Un cIOS avec fakemote permet d'utiliser des manettes DS3/DS4 USB comme Télécommandes Wii. Les stockages USB nécessitent un cIOS base-58.",
    "Takes effect the next time RiftWii starts.":
        "Prendra effet au prochain démarrage de RiftWii.",
    "Starting":
        "Démarrage",
    "Dumping files from":
        "Extraction des fichiers depuis",
    "The game takes over the screen when it is ready.":
        "Le jeu prend le contrôle de l'écran lorsqu'il est prêt.",
    "Opening the game...":
        "Ouverture du jeu...",
    "GameCube adapter":
        "Adaptateur GameCube",
    "Test":
        "Tester",
    "Welcome to RiftWii":
        "Bienvenue dans RiftWii",
    "RiftWii starts your Wii games with Riivolution-format mods, from the disc, a USB drive or the SD card. Your game files are never changed. This short tour shows the basics.":
        "RiftWii lance vos jeux Wii avec des mods au format Riivolution, depuis le disque, un stockage USB ou la carte SD. Vos jeux ne sont jamais modifiés. Ce court guide présente les bases.",
    "Your games":
        "Vos jeux",
    "Put games in the wbfs or games folder at the top of the SD card or the USB drive (WBFS, ISO or RVZ). A disc in the drive shows up too. Home lists games that have mods first: press 1, or the round button at the bottom left, to see all your games.":
        "Placez vos jeux dans le dossier wbfs ou games à la racine de la carte SD ou du stockage USB (format WBFS, ISO ou RVZ). Les disques insérés apparaissent aussi. L'accueil liste en premier les jeux moddés : appuyez sur 1 pour tout voir.",
    "Buttons":
        "Boutons",
    "Point with the Wii Remote and press A, or use the D-pad. -/+ turn Home pages; Classic and GameCube L/R do too (GameCube: full clicks). Hold L with the D-pad for GameCube letter jumps. On Home, GameCube Z opens Settings and B searches. B goes back on other screens; HOME (GameCube Start) opens the HOME Menu; on a Channels banner, GameCube Start plays the game instead.":
        "Pointez avec la Télécommande Wii et appuyez sur A, ou utilisez la croix. -/+ tournent les pages de l'accueil ; L/R aussi sur Classique et GameCube (jusqu'au clic). Maintenez L avec la croix pour sauter des lettres sur GameCube. À l'accueil, Z ouvre les paramètres et B la recherche. B revient ailleurs ; HOME (Start sur GameCube) ouvre le menu HOME ; sur une bannière de Chaînes, Start sur GameCube lance le jeu.",
    "You're all set":
        "Vous êtes prêt",
    "Next":
        "Suivant",
    "Skip":
        "Passer",
    "Let's go":
        "C'est parti",
    "Tutorial":
        "Tutoriel",
    "Show":
        "Afficher",
    "Credits and license":
        "Crédits et licence",
    "The credits could not be unpacked. NOTICE.md, in the source and in each release, lists every piece of RiftWii with its origin and license.":
        "Impossible de décompresser les crédits. NOTICE.md, dans le code source et dans chaque version, liste chaque partie de RiftWii avec son origine et sa licence.",
    "View":
        "Voir",
    "Adapter: working":
        "Adaptateur : fonctionnel",
    "Adapter: working. For rumble, plug in its gray USB plug too.":
        "Adaptateur : fonctionnel. Pour les vibrations, branchez aussi sa prise USB grise.",
    "Adapter: starting...":
        "Adaptateur : démarrage...",
    "Adapter: another program is using it, waiting":
        "Adaptateur : utilisé par un autre programme, en attente",
    "Adapter: it did not answer ({1}), trying again":
        "Adaptateur : pas de réponse ({1}), nouvel essai",
    "Adapter: not found. Plug in its black USB plug.":
        "Adaptateur : introuvable. Branchez sa prise USB noire.",
    "Press buttons on a controller in the adapter, or on a USB pad, to see them here. In a game that supports the GameCube controller, they fill the ports that have no controller plugged in.":
        "Appuyez sur les boutons d'une manette branchée à l'adaptateur, ou d'une manette USB, pour les voir ici. Dans un jeu compatible avec la manette GameCube, elles prennent les ports où aucune manette n'est branchée.",
    "This IOS has no USB HID (IOS{1}). Choose IOS 58 or a d2x cIOS as the Menu IOS.":
        "Cet IOS ne gère pas le USB HID (IOS{1}). Choisissez l'IOS 58 ou un cIOS d2x comme IOS du menu.",
    "Port {1}":
        "Port {1}",
    "nothing plugged in":
        "rien de branché",
    "Check":
        "Vérifier",
    "Asking GitHub...":
        "Interrogation de GitHub...",
    "RiftWii {1} is out: {2}":
        "RiftWii {1} est disponible : {2}",
    "RiftWii {1} is the newest version.":
        "RiftWii {1} est la version la plus récente.",
    "Could not check: {1}":
        "Vérification impossible : {1}",
    "Favourites":
        "Favoris",
    "Favourite":
        "Favori",
    "No favourite is on these drives. Mark games on their page. Press 1 for all games.":
        "Aucun favori sur ces stockages. Marquez des jeux depuis leur page. Appuyez sur 1 pour tous les jeux.",
    "Could not save the settings to the SD card.":
        "Impossible d'enregistrer les paramètres sur la carte SD.",
    "Video mode":
        "Mode vidéo",
    "Game language":
        "Langue du jeu",
    "The console's":
        "Celle de la console",
    "Automatic":
        "Automatique",
    "Japanese":
        "Japonais",
    "English":
        "Anglais",
    "German":
        "Allemand",
    "French":
        "Français",
    "Spanish":
        "Espagnol",
    "Italian":
        "Italien",
    "Dutch":
        "Néerlandais",
    "Chinese (simplified)":
        "Chinois (simplifié)",
    "Chinese (traditional)":
        "Chinois (traditionnel)",
    "Korean":
        "Coréen",
    "The TV signal the game sends. PAL 50 Hz needs a TV that takes it, 480p a component cable.":
        "Signal TV émis par le jeu. Le PAL 50 Hz exige un téléviseur compatible, le 480p un câble YUV (Composante).",
    "Online server":
        "Serveur en ligne",
    "Home tiles":
        "Tuiles de l'accueil",
    "Covers":
        "Jaquettes",
    "Names":
        "Noms",
    "Shelf":
        "Étagère",
    "Carousel":
        "Carrousel",
    "3D covers":
        "Jaquettes 3D",
    "Plays with":
        "Se joue avec",
    "Channels":
        "Chaînes",
    "Channel corners":
        "Coins des chaînes",
    "Square corners":
        "Coins carrés",
    "Slightly round":
        "Peu arrondis",
    "Round corners":
        "Coins arrondis",
    "Extra round":
        "Très arrondis",
    "Grid spacing":
        "Espacement des tuiles",
    "Roomy":
        "Aéré",
    "Widescreen menu":
        "Menu 16:9",
    "Screen size":
        "Taille de l'écran",
    "Custom (no wfc_domain set)":
        "Personnalisé (wfc_domain non défini)",
    "Getting covers: {1} left":
        "Récupération des jaquettes GameTDB : {1} restante(s)",
    "Covers could not be downloaded ({1}). To try again, use Settings > Online > Download missing covers.":
        "Impossible de télécharger les jaquettes ({1}). Pour réessayer : Paramètres > En ligne > Télécharger les jaquettes manquantes.",
    "Cover":
        "Jaquette",
    "Download again":
        "Re-télécharger",
    "GameTDB cover":
        "Jaquette GameTDB",
    "Choose cover":
        "Choisir la jaquette",
    "Second cover":
        "Deuxième jaquette",
    "The mod's cover":
        "La jaquette du mod",
    "Third cover":
        "Troisième jaquette",
    "Fourth cover":
        "Quatrième jaquette",
    "First":
        "Première",
    "Second":
        "Deuxième",
    "GameTDB has only one cover for this game.":
        "GameTDB n'a qu'une jaquette pour ce jeu.",
    "Downloading the cover...":
        "Téléchargement de la jaquette...",
    "Cover downloaded.":
        "Jaquette téléchargée.",
    "GameTDB has no cover for this game.":
        "GameTDB ne possède aucune jaquette pour ce jeu.",
    "Could not download the cover: {1}":
        "Impossible de télécharger la jaquette : {1}",
    "Menu sounds":
        "Sons du menu",
    "Normal":
        "Normal",
    "Quiet":
        "Discret",
    "Quitting a game":
        "Quitter le jeu",
    "Back to RiftWii":
        "Retour à RiftWii",
    "Menu music":
        "Musique du menu",
    "In-game screenshots":
        "Captures d'écran en jeu",
    "Launch music":
        "Au lancement",
    "Keep playing":
        "Continuer",
    "Fade out":
        "Fondu sortant",
    "The Channels view already plays a game's banner music on its banner screen.":
        "La vue Chaînes joue déjà la musique de la bannière d'un jeu sur son écran de bannière.",
    "Disc art":
        "Image du disque",
    "On a Wii U the GameCube adapter may only work in game from the lower back USB port.":
        "Sur Wii U, l'adaptateur GameCube peut ne fonctionner en jeu que sur le port USB arrière du bas.",
    "This game needs nearly all of the Wii's memory, and this RVZ's {1} KiB blocks take about {2} KB of it in game: Newer Super Mario Bros. Wii crashed that way. If it crashes, convert the RVZ again in Dolphin with a block size of 32 KiB.":
        "Ce jeu utilise presque toute la mémoire de la Wii, et les blocs de {1} Kio de ce RVZ en prennent environ {2} Ko pendant le jeu: c'est ainsi que Newer Super Mario Bros. Wii plantait. S'il plante, reconvertissez le RVZ dans Dolphin avec une taille de bloc de 32 Kio.",
    "Packs on USB are experimental; if it fails, copy them to SD.":
        "Les packs sur USB sont expérimentaux; en cas de problème, copiez-les sur la carte SD.",
    "RVZ is experimental for GameCube games; if it fails, use an ISO copy.":
        "Le RVZ est expérimental pour les jeux GameCube; en cas de problème, utilisez une copie ISO.",
    "Play at your own risk:":
        "À utiliser à vos risques :",
    "CTGP Revolution starts offline only from RiftWii: online and LAN play are off, and the ghosts you save can't be uploaded.":
        "CTGP Revolution démarre hors ligne uniquement depuis RiftWii : le jeu en ligne et en LAN est désactivé, et les fantômes que vous enregistrez ne peuvent pas être envoyés.",
    "CTGP-R's channel (sd:/apps/ctgpr/boot.dol) is missing, so nothing was started. Put CTGP-R's apps/ctgpr folder on the SD card.":
        "La chaîne de CTGP-R (sd:/apps/ctgpr/boot.dol) est introuvable, rien n'a été démarré. Placez le dossier apps/ctgpr de CTGP-R sur la carte SD.",
    "CTGP-R's settings file (sd:/ctgpr/config.ini) could not be written, so nothing was started. Check that the SD card is not locked or full.":
        "Le fichier de réglages de CTGP-R (sd:/ctgpr/config.ini) n'a pas pu être écrit, rien n'a été démarré. Vérifiez que la carte SD n'est ni verrouillée ni pleine.",
    "CTGP-R can't start Mario Kart Wii from the SD card, because CTGP-R uses the SD card for its own files. Put Mario Kart Wii on a USB drive, or use the disc.":
        "CTGP-R ne peut pas lancer Mario Kart Wii depuis la carte SD, car CTGP-R utilise la carte SD pour ses propres fichiers. Placez Mario Kart Wii sur un périphérique USB, ou utilisez le disque.",
    " (and {1} more)":
        " (et {1} autre(s))",
    "Code builds on the USB drive won't work. Move {1} to the SD card.":
        "Les builds de code sur USB ne fonctionnent pas. Déplacez {1} sur la carte SD.",
    "This won't work: code builds like Project+ have to be on the SD card, not the USB drive. Move {1} to the same spot on your SD card and try again. Your games can stay on USB.":
        "Impossible : les mods de type Project+ doivent figurer sur la carte SD. Déplacez {1} au même emplacement sur la SD. Vos jeux peuvent rester sur l'USB.",
    "Code builds need the game on USB or disc, not the SD card.":
        "Les builds de code nécessitent le jeu sur USB ou disque, pas sur la SD.",
    "{1} is on the USB drive: the game has to be there too.":
        "{1} est sur le stockage USB : le jeu doit s'y trouver également.",
    "This won't work: {1} is on the USB drive, and RiftWii reads the USB drive during a game only when the game is on it too. Put the game on the USB drive, or put {1} in the riftwii folder on your SD card.":
        "Échec : {1} est sur le stockage USB. RiftWii n'accède au stockage USB en jeu que si le jeu y est aussi stocké. Mettez le jeu sur l'USB, ou placez {1} dans le dossier riftwii de votre SD.",
    "Updating RiftWii":
        "Mise à jour de RiftWii",
        "RiftWii {1} is out. Installing it now; this takes a few minutes.":
        "RiftWii {1} est disponible. Installation en cours; cela prend quelques minutes.",
    "Downloading RiftWii ({1} of {2} MB)":
        "Téléchargement de RiftWii ({1} sur {2} Mo)",
    "Downloading RiftWii...":
        "Téléchargement de RiftWii...",
    "Downloading plugins ({1} of {2} MB)":
        "Téléchargement des plugins ({1} sur {2} Mo)",
    "Downloading plugins...":
        "Téléchargement des plugins...",
    "Checking the download...":
        "Vérification du téléchargement...",
    "Writing to the SD card...":
        "Écriture sur la carte SD...",
    "Update failed":
        "Échec de la mise à jour",
    "RiftWii {1} could not be installed: {2}. This version keeps working; the new one is at {3}":
        "RiftWii {1} n'a pas pu être installé : {2}. La version actuelle reste fonctionnelle; la nouvelle est à {3}",
    "OK":
        "OK",
    "RiftWii updated":
        "RiftWii mis à jour",
    "RiftWii {1} is installed ({2}). Restart RiftWii now to use it?":
        "RiftWii {1} est installé ({2}). Redémarrer RiftWii maintenant pour l'utiliser ?",
    "Later":
        "Plus tard",
    "RiftWii {1} is installed. Start RiftWii again to use it.":
        "RiftWii {1} est installé. Relancez RiftWii pour l'utiliser.",
    "Update available":
        "Mise à jour disponible",
    "Not now":
        "Pas maintenant",
    "Are you sure?":
        "Êtes-vous sûr ?",
    "No release is out yet. This is RiftWii {1}.":
        "Aucune version disponible pour le moment. Version actuelle : RiftWii {1}.",
    "SD card: {1}":
        "Carte SD : {1}",
    "USB drive: {1}":
        "Stockage USB : {1}",
    "Drive problem":
        "Problème de stockage",
    "Wii U drive":
        "Stockage de Wii U",
    "USB: a Wii U drive (RiftWii leaves it alone)":
        "USB : un stockage de Wii U (RiftWii ne l'utilise pas)",
    "USB: Dragon Quest X's drive":
        "USB : le stockage de Dragon Quest X",
    "Encrypted drive":
        "Stockage chiffré",
    "USB: an encrypted drive, maybe Dragon Quest X's (left alone)":
        "USB : un stockage chiffré, peut-être celui de Dragon Quest X (RiftWii ne l'utilise pas)",
    "The USB drive plugged in is encrypted: it may be Dragon Quest X's drive, or a Wii U's own drive. RiftWii can't read it without this Wii's WFS key (sd:/riftwii/wfskey.bin), so it leaves it alone. If it holds Dragon Quest X, keep it as it is: the game starts from the Wii's channels.":
        "Le stockage USB branché est chiffré : ce peut être celui de Dragon Quest X, ou celui d'une Wii U. RiftWii ne peut pas le lire sans la clé WFS de cette Wii (sd:/riftwii/wfskey.bin), il ne l'utilise donc pas. S'il contient Dragon Quest X, laissez-le tel quel : le jeu se lance depuis les chaînes de la Wii.",
    "Games on that drive are not listed. Check the drive on a computer; details are in sd:/riftwii/session.log.":
        "Les jeux de ce stockage ne sont pas listés. Vérifiez le stockage sur PC; détails dans sd:/riftwii/session.log.",
    "SD card problems":
        "Problème de carte SD",
    "The SD card had trouble while the last game was saving. The details are in sd:/riftwii/cardlog.txt; please send that file to the RiftWii developers.":
        "La carte SD a rencontré une erreur durant la dernière sauvegarde. Consultez sd:/riftwii/cardlog.txt et transmettez-le aux développeurs.",
    "Before you play":
        "Avant de jouer",
    "Press Start again to play.":
        "Appuyez à nouveau sur Démarrer pour jouer.",
    "Game cIOS":
        "cIOS du jeu",
    "Add RiftWii to the Wii Menu?":
        "Ajouter RiftWii au menu Wii ?",
    "RiftWii can have a channel on the Wii Menu, so it starts without the Homebrew Channel. The channel only starts RiftWii from your SD card: RiftWii's updates keep working and the channel never needs reinstalling. The channel installer opens, then brings you back here. Settings can open it again later.":
        "RiftWii peut créer une chaîne sur le menu Wii pour se lancer directement. La chaîne lance la version sur carte SD : les mises à jour fonctionnent sans réinstallation. L'installeur va s'ouvrir puis revenir ici.",
    "Open installer":
        "Ouvrir l'installeur",
    "No thanks":
        "Non merci",
    "Installed":
        "Installée",
    "Add":
        "Ajouter",
    "Open the channel installer?":
        "Ouvrir l'installeur de chaîne ?",
    "Open":
        "Ouvrir",
    "Cancel":
        "Annuler",
    "and {1} more":
        "et {1} de plus",
    "No online play":
        "Pas de jeu en ligne",
    "Left to the pack":
        "Laissé au pack",
    "Nothing picked in this mod":
        "Rien de choisi dans ce mod",
    "{1} is switched on, but none of its options are picked, so it would change nothing. Turn it off and start the game?":
        "{1} est activé, mais aucune de ses options n'est choisie : il ne changerait rien. Le désactiver et lancer le jeu ?",
    "The RiftWii channel":
        "La chaîne RiftWii",
    "Opening the installer for":
        "Ouverture de l'installeur pour",
    "RiftWii starts again when it is done.":
        "RiftWii redémarrera une fois l'opération terminée.",
    "Copy apps/riftwii_channel from the RiftWii zip to the SD card first":
        "Copiez d'abord apps/riftwii_channel depuis le zip de RiftWii vers la carte SD",
    "Dolphin checks real signatures, so the channel can only be installed on a Wii":
        "Dolphin vérifiant les signatures officielles, cette chaîne s'installe uniquement sur une vraie Wii",
    "Installing the channel needs a d2x cIOS in slot 249, 250 or 251":
        "L'installation nécessite un cIOS d2x dans les slots 249, 250 ou 251",
    "this start of RiftWii has no hardware access, which the installer needs. Start RiftWii from the Homebrew Channel or the RiftWii channel (version 9 or newer)":
        "RiftWii a été lancé cette fois sans accès au matériel, dont l'installeur a besoin. Lancez RiftWii depuis le Homebrew Channel ou la chaîne RiftWii (version 9 ou plus récente)",
    "(Log: sd:/riftwii/session.log)":
        "(Journal : sd:/riftwii/session.log)",
    "RiftWii needs an SD card":
        "RiftWii nécessite une carte SD",
    "USB mode is not supported yet":
        "Le mode 100% USB n'est pas encore pris en charge",
    "No SD card was found":
        "Aucune carte SD trouvée",
    "RiftWii was started from a USB drive. It keeps its settings, logs and saves on the SD card, so for now it needs one to run. Copy the sd-card folder from the RiftWii zip to a FAT32 SD card, put the card in the Wii and start RiftWii from it.":
        "RiftWii a été démarré depuis un stockage USB. Il nécessite une carte SD pour ses paramètres et sauvegardes. Copiez le dossier sd-card du fichier zip sur une carte SD au format FAT32 puis insérez-la.",
    "RiftWii keeps its settings, logs and saves on the SD card and could not read one. Put a FAT32 SD card in the Wii with the sd-card folder from the RiftWii zip on it, then start RiftWii again.":
        "Impossible de lire la carte SD contenant vos configurations et sauvegardes. Veuillez insérer une carte SD FAT32 munie du dossier sd-card extrait de l'archive zip.",
    "Need a card? Scan this.":
        "Besoin d'une carte ? Scannez ceci.",
    "The SD card could not be read":
        "Impossible de lire la carte SD",
    "RiftWii started again and could not read the SD card this time. Press Try again. If that doesn't help, turn the Wii off, push the card in firmly and start RiftWii again.":
        "RiftWii a redémarré et n'a pas pu lire la carte SD cette fois. Appuyez sur Réessayer. Si cela ne suffit pas, éteignez la Wii, enfoncez bien la carte et relancez RiftWii.",
    "Try again":
        "Réessayer",
    "The SD card was read.":
        "La carte SD a été lue.",
    "Is this a burned disc?":
        "S'agit-il d'un disque gravé ?",
    "The drive could not read this disc. If it is a burned disc, RiftWii can read it through d2x on older Wiis (later Wii drives read only Nintendo discs). Burned discs can wear out the disc drive sooner: use them at your own risk. The menu then restarts under IOS{1} for this session.":
        "Le lecteur n'a pas pu lire ce disque. S'il est gravé, RiftWii peut le lire via d2x sur les anciennes Wii (les modèles récents lisent uniquement les disques originaux). Les disques gravés usent la lentille plus rapidement. Le menu redémarrera sous l'IOS{1}.",
    "Burned disc: it wears the Wii's disc drive more than a pressed disc does. Play at your own risk.":
        "Disque gravé : usure prématurée de la lentille par rapport à un disque officiel. À utiliser à vos risques.",
    "Try with d2x":
        "Essayer avec d2x",
    "The menu runs under IOS{1} for this session, to read burned discs. Pick the disc.":
        "Le menu s'exécute sous l'IOS{1} pour cette session afin de lire les disques gravés. Sélectionnez le disque.",
    "The drive cannot read this disc, even through d2x. Later Wii drives read only Nintendo discs, never burned ones; on an older Wii, the burn may be bad.":
        "Lecture impossible même via d2x. Les lecteurs Wii récents refusent les disques gravés; sur une ancienne Wii, la gravure est peut-être défectueuse.",
    "The drive cannot read this disc. If it is a burned disc, RiftWii needs a d2x cIOS to read it.":
        "Le lecteur ne peut pas lire ce disque. Si c'est un disque gravé, un cIOS d2x est indispensable.",
    "RiftWii could not restart. Start it again from the Homebrew Channel.":
        "Redémarrage de RiftWii impossible. Relancez-le depuis la Chaîne Homebrew.",
    "1 game":
        "1 jeu",
    "{1} games":
        "{1} jeux",
    "Search \"{1}\"":
        "Rechercher \"{1}\"",
    "No game matches \"{1}\". Press 1 for all games.":
        "Aucun jeu ne correspond à \"{1}\". Appuyez sur 1 pour tous les afficher.",
    "1: all games":
        "1 : tous les jeux",
    "Search games":
        "Rechercher un jeu",
    "Search":
        "Rechercher",
    "Space":
        "Espace",
    "Clear":
        "Effacer",
    "Del":
        "Suppr",
    "Homebrew Channel":
        "Chaîne Homebrew",
    "Wii Menu":
        "Menu Wii",
    "Power off":
        "Éteindre",
    "HOME Menu":
        "Menu HOME",
    "Close":
        "Fermer",
    "Sending a report":
        "Envoi du rapport",
    "Gathering the logs and sending them. This can take half a minute...":
        "Collecte et envoi des journaux d'erreurs en cours (environ 30 secondes)...",
    "Report not sent":
        "Rapport non envoyé",
    "It could not be sent: {1}. It is saved on the SD card as sd:/riftwii/report.txt: send that file instead.":
        "Échec de l'envoi : {1}. Le fichier est sauvegardé sous sd:/riftwii/report.txt pour transmission manuelle.",
    "It could not be sent or saved: {1}":
        "Impossible d'envoyer ou de sauvegarder le rapport : {1}",
    "Send this link to whoever is helping you, or scan the code with a phone:":
        "Transmettez ce lien à votre assistant ou scannez ce QR code :",
    "The report was too big, so parts of it were left out.":
        "Rapport trop volumineux : certaines parties ont été omises.",
    "Report sent":
        "Rapport envoyé",
    "It holds RiftWii's logs and settings, the game's choices and packs, and which console, IOS and controllers this is. It goes to dpaste.com, or paste.rs when dpaste.com can't be reached, where anyone with its link can read it.":
        "Contient la configuration, l'IOS, les manettes et les journaux de RiftWii. Hébergé publiquement sur dpaste.com ou paste.rs pour être partagé via le lien.",
    "RiftWii crashed last time":
        "RiftWii a planté la dernière fois",
    "The game crashed last time":
        "Le jeu a planté la dernière fois",
    "The last launch failed":
        "Le dernier lancement a échoué",
    "RiftWii ran out of memory last time":
        "RiftWii a manqué de mémoire la dernière fois",
    "RiftWii ran out of memory and restarted.":
        "RiftWii a manqué de mémoire et a redémarré.",
    "Send a report of what happened?":
        "Envoyer un rapport d'incident ?",
    "Send":
        "Envoyer",
    "Send a problem report":
        "Envoyer un rapport de problème",
    "Send a problem report?":
        "Transmettre un rapport de dysfonctionnement ?",
    "Left as it was.":
        "Aucune modification effectuée.",
    "Theme":
        "Thème",
    "Default":
        "Par défaut",
    "No themes in sd:/riftwii/themes. The zip's themes folder has one to copy there.":
        "Aucun thème trouvé dans sd:/riftwii/themes. L'archive zip d'origine en propose à installer.",
    "Restart the menu?":
        "Redémarrer le menu ?",
    "Restart":
        "Redémarrer",
    "Theme: {1}":
        "Thème : {1}",
    "Clock":
        "Horloge",
    "12-hour":
        "12 heures",
    "24-hour":
        "24 heures",
    "Menu font":
        "Police du menu",
    "Add a picture:":
        "Ajouter une image :",
    "The Wii Menu's font could not be read, so RiftWii's is used.":
        "Police originale du menu Wii introuvable, utilisation de la police native de RiftWii.",
    "Files from a Mac on the SD card":
        "Fichiers cachés macOS sur la carte SD",
    "This SD card has hidden files that macOS makes when it copies (names that start with \"._\"). RiftWii skips them, but they fill the card and can confuse other homebrew. To remove them, put the card in your Mac, open Terminal and type: dot_clean -m /Volumes/ followed by the card's name. On Windows, delete the files whose names start with \"._\".":
        "Cette carte contient des fichiers système macOS commençant par \"._\". RiftWii les ignore mais ils prennent de la place. Pour les supprimer sur Mac, utilisez la commande Terminal `dot_clean -m /Volumes/[NomCarte]`. Sur Windows, supprimez manuellement les fichiers \"._\".",
    "RiftWii doesn't play CISO files. Convert it to ISO or RVZ with Dolphin (right-click the game, Convert File).":
        "RiftWii ne lance pas les fichiers CISO. Convertissez-le en ISO ou RVZ avec Dolphin (clic droit sur le jeu, Convertir le fichier).",
    "This code mod can't start":
        "Ce mod de code ne peut pas démarrer",
    "Start with RiftWii's extras?":
        "Démarrer avec les extras de RiftWii ?",
    "Most code mods run with RiftWii's extras. If one stays on a black screen, start it without. Set Extras on the Mods page to stop this question.":
        "La plupart des mods de code marchent avec les extras de RiftWii. Écran noir ? Démarrez-le sans. Réglez Extras sur la page Mods pour ne plus voir cette question.",
    "Back to RiftWii, game settings":
        "Retour, réglages du jeu",
    "Extras":
        "Extras",
    "Crash logs":
        "Journaux de plantage",
    "On: the way back to RiftWii, Reset, this page's game settings, the 480p fix and online play. Off: as the mod's own loader. Ask every launch: this question at every launch.":
        "Activé : retour à RiftWii, Reset, les réglages du jeu de cette page, le correctif 480p et le jeu en ligne. Désactivé : comme son propre chargeur. Demander à chaque fois : cette question à chaque lancement.",
    "Off: no crash report. On: saves a crash report to the SD card if {1} crashes, using about 4 KB of the game's memory (some mods freeze with it on).":
        "Désactivé : pas de rapport. Activé : enregistre un rapport sur la carte SD si {1} plante, avec environ 4 Ko de la mémoire du jeu (certains mods se figent avec).",
    "Could not write sd:/riftwii/codemods.txt: the answer lasts until RiftWii closes.":
        "Impossible d'écrire sd:/riftwii/codemods.txt : la réponse vaut jusqu'à la fermeture de RiftWii.",
    "This answer was not kept: sd:/riftwii/codemods.txt can't take it now.":
        "Cette réponse n'a pas été gardée : sd:/riftwii/codemods.txt ne peut pas la prendre pour l'instant.",
    "Ask every launch":
        "Demander à chaque fois",
    "With extras":
        "Avec les extras",
    "Without extras":
        "Sans extras",
    "As the mod's own loader":
        "Comme le chargeur du mod",
    "{1} has more codes than the game has room for ({2}, room for {3}). It needs the file gameconfig.txt (or gc.txt) from the same download as the mod. Copy it into the mod's own folder on the SD card, {4}, so it can't replace another mod's. Not in the download? Ask whoever made the mod.":
        "{1} contient plus de codes que la mémoire disponible ({2}, limite à {3}). Le fichier gameconfig.txt (ou gc.txt) inclus avec le mod est requis dans {4}.",
    "The codes take {1}, but {2} only makes room for {3}. Turn off some cheats on this game's Cheats page, or turn off a code mod.":
        "Les codes requièrent {1}, mais {2} n'alloue que {3}. Désactivez certains codes de triche ou mods de code pour libérer de la mémoire.",
    "Aspect ratio":
        "Rapport d'aspect",
    "Wii Remote speaker":
        "Haut-parleur de la Télécommande Wii",
    "Region strings fix":
        "Correction des chaînes régionales",
    "Controllers act as":
        "Les manettes jouent comme",
    "Classic":
        "Classique",
    "Controls from a pack: 'Controllers act as' is off.":
        "Contrôles du pack : sans 'Les manettes jouent comme'.",
    "Pack not checked: 'Controllers act as' is off.":
        "Pack non vérifié : sans 'Les manettes jouent comme'.",
    "Sideways":
        "À l'horizontale",
    "Pointing":
        "Pointage",
    "Each GameCube controller plays as a Classic Controller (port 1 as Wii Remote 1 and so on), for games that take one.":
        "Chaque manette GameCube joue comme une manette Classic (le port 1 comme la Télécommande Wii 1, et ainsi de suite), dans les jeux qui l'acceptent.",
    "Default: GameCube controllers work only in games made for them. Pick a Wii controller for them to play as one in this game.":
        "Par défaut : les manettes GameCube ne fonctionnent que dans les jeux faits pour elles. Choisissez une manette Wii pour qu'elles jouent comme elle dans ce jeu.",
    "Each Classic Controller plays as a GameCube controller in the first free port, for games that take GameCube controllers but not a Classic Controller. ZR and ZL are Z, + and - are Start. Its HOME opens the HOME Menu, and the game doesn't see the Wii Remote it's plugged into. In a game where RiftWii can't open the HOME Menu, the game sees that Wii Remote with nothing plugged in, and the Classic Controller's HOME is its HOME. If all four ports are taken, the game gets it as a Classic Controller instead.":
        "Chaque Manette Classique joue comme une manette GameCube dans le premier port libre, pour les jeux qui acceptent les manettes GameCube mais pas la Manette Classique. ZR et ZL sont Z, + et - sont Start. Son HOME ouvre le menu HOME, et le jeu ne voit pas la Télécommande Wii à laquelle elle est branchée. Dans un jeu où RiftWii ne peut pas ouvrir le menu HOME, le jeu voit cette Télécommande Wii sans rien de branché, et le HOME de la Manette Classique est le sien. Si les quatre ports sont pris, le jeu la reçoit comme une Manette Classique.",
    "In games where RiftWii can read it, a Classic Controller plays the same way (its right stick as the C-stick, - as -, HOME as HOME), with its own Wii Remote's number if no GameCube controller or other Classic Controller uses it, otherwise the first number free, waiting while none is.":
        "Dans les jeux où RiftWii peut la lire, une Manette Classique joue de la même façon (son stick droit comme le stick C, - comme -, HOME comme HOME), avec le numéro de sa propre Télécommande Wii si aucune manette GameCube ni autre Manette Classique ne l'utilise, sinon avec le premier numéro libre, et attend tant qu'il n'y en a aucun.",
    "Wii Remote + Nunchuk":
        "Télécommande Wii + Nunchuk",
    "Each GameCube controller plays as a Wii Remote with a Nunchuk (port 1 as Wii Remote 1 and so on): X shakes it, the C-stick moves the pointer.":
        "Chaque manette GameCube joue comme une Télécommande Wii avec un Nunchuk (le port 1 comme la Télécommande Wii 1, et ainsi de suite) : X la secoue, le stick C déplace le pointeur.",
    "Sideways Wii Remote":
        "Télécommande Wii à l'horizontale",
    "Each GameCube controller plays as a Wii Remote held sideways (port 1 as Wii Remote 1 and so on): A is 2, B is 1, the control stick is its D-pad, the C-stick tilts it or aims, a tap of L toggles the pointer, R shakes it.":
        "Chaque manette GameCube joue comme une Télécommande Wii tenue à l'horizontale (le port 1 comme la Télécommande Wii 1, et ainsi de suite) : A est le 2, B est le 1, le stick de contrôle est sa croix directionnelle, le stick C l'incline ou vise, un appui sur L affiche ou masque le pointeur, R la secoue.",
    "In a game where RiftWii can't read Classic Controllers, the game gets them as Classic Controllers.":
        "Dans un jeu où RiftWii ne peut pas lire les Manettes Classiques, le jeu les reçoit comme Manettes Classiques.",
    "A code build doesn't use it.":
        "Une build de code ne l'utilise pas.",
    "Not in this game: it clears the memory RiftWii needs for this.":
        "Pas dans ce jeu : il efface la mémoire dont RiftWii a besoin pour cela.",
    "Pointing Wii Remote":
        "Télécommande Wii pointée",
    "Each GameCube controller plays as a Wii Remote pointed at the screen (port 1 as Wii Remote 1 and so on): the control stick moves the pointer, X is 1, Y is 2, the C-stick tilts it, R shakes it.":
        "Chaque manette GameCube joue comme une Télécommande Wii pointée vers l'écran (le port 1 comme la Télécommande Wii 1, et ainsi de suite) : le stick de contrôle déplace le pointeur, X est le 1, Y est le 2, le stick C l'incline, R la secoue.",
    "Default: an enabled pack asks for {1}, so the GameCube controllers play that way. Pick another choice to change it.":
        "Par défaut : un pack activé demande {1}, donc les manettes GameCube jouent ainsi. Choisissez une autre option pour changer cela.",
    "Don't show again":
        "Ne plus afficher",
    "Waiting for a cover download to finish...":
        "Attente de la fin d'un téléchargement de jaquette...",
    "Waiting for a box art download to finish...":
        "Attente de la fin d'un téléchargement de jaquette...",
    "Stopping the theme download...":
        "Arrêt du téléchargement des thèmes...",
    "Waiting for the update check to finish...":
        "Attente de la fin de la recherche de mise à jour...",
    "Disc Channel":
        "Chaîne disques",
    "Would you like the Disc Channel to appear on the home screen?":
        "Voulez-vous afficher la Chaîne disques sur l'écran d'accueil ?",
    "Yes":
        "Oui",
    "No":
        "Non",
    "The Wii Menu's font needs hardware access or a d2x cIOS, and neither worked this time, so RiftWii's font is used. Start RiftWii from an up to date Homebrew Channel or the RiftWii channel (version 9).":
        "La police du menu Wii nécessite un accès au matériel ou un cIOS d2x, et aucun des deux n'a fonctionné cette fois : la police de RiftWii est utilisée. Lancez RiftWii depuis une Chaîne Homebrew à jour ou la chaîne RiftWii (version 9).",
    "A to Z":
        "De A à Z",
    "Change":
        "Modifier",
    "Check each cIOS":
        "Vérifier chaque cIOS",
    "Check each cIOS?":
        "Vérifier chaque cIOS ?",
    "Checking the USB ports":
        "Vérification des ports USB",
    "Downloaded: still {1} cheats, the list was already the latest.":
        "Téléchargé : toujours {1} codes, la liste était déjà à jour.",
    "Downloaded: {1} cheats now ({2} before).":
        "Téléchargé : {1} codes maintenant ({2} avant).",
    "Front":
        "Avant",
    "GameCube rumble":
        "Vibrations GameCube",
    "Games from":
        "Jeux depuis",
    "Games from the SD card or a USB drive run on a d2x cIOS, not on the menu's IOS 58. RiftWii restarts, asks each IOS whether it sees the adapter where it is plugged in now, and shows the answer on Home. Then send a problem report.":
        "Les jeux de la carte SD ou d'un stockage USB tournent sur un cIOS d2x, pas sur l'IOS 58 du menu. RiftWii redémarre, demande à chaque IOS s'il voit l'adaptateur là où il est branché, et affiche la réponse sur l'accueil. Envoyez ensuite un rapport de problème.",
    "Gets the latest cheats from the GeckoCodes archive. Your own cheats and values stay.":
        "Récupère les derniers codes de l'archive GeckoCodes. Vos propres codes et valeurs sont conservés.",
    "Getting a USB drive working":
        "Faire fonctionner un stockage USB",
    "Help":
        "Aide",
    "Home order":
        "Ordre de l'accueil",
    "Home starts on":
        "Accueil s'ouvre sur",
    "Home starts on: {1}":
        "Accueil s'ouvre sur : {1}",
    "First page":
        "Première page",
    "Last game":
        "Dernier jeu",
    "Its values":
        "Ses valeurs",
    "Its values could not be found in the file.":
        "Ses valeurs sont introuvables dans le fichier.",
    "Last played":
        "Dernier joué",
    "Most played":
        "Plus joués",
    "Play":
        "Jouer",
    "Play history":
        "Historique de jeu",
    "Scan the code for the guide.":
        "Scannez le code pour le guide.",
    "Set values":
        "Définir les valeurs",
    "Test switches are on":
        "Des réglages de test sont actifs",
    "Test switches cleared: games start with all of RiftWii's fixes again.":
        "Réglages de test effacés : les jeux démarrent de nouveau avec tous les correctifs de RiftWii.",
    "The cheat has no notes about its values: its author's page may say what they are.":
        "Ce code n'a pas de notes sur ses valeurs : la page de son auteur les indique peut-être.",
    "The menu restarts to show it when you leave Settings.":
        "Le menu redémarre pour l'afficher quand vous quittez les paramètres.",
    "Your order":
        "Votre ordre",
    "Let go of A: put it down   At a side: turn the page":
        "Relâchez A : poser   Sur un côté : tourner la page",
    "D-pad: move   A: put it down   B: put it back":
        "Croix : déplacer   A : poser   B : remettre",
    "1: view   2: settings   -/+: pages   B+A: move":
        "1 : vue   2 : paramètres   -/+ : pages   B+A : déplacer",
    "1: view  2: settings  B: A-Z  B+A: move":
        "1 : vue  2 : réglages  B : A-Z  B+A : déplacer",
    "1: view   2: settings   -/+: pages":
        "1 : vue   2 : paramètres   -/+ : pages",
    "The values were not saved: {1}":
        "Les valeurs n'ont pas été enregistrées : {1}",
    "This cheat has values to fill in (the X's): press A to set them.":
        "Ce code a des valeurs à remplir (les X) : appuyez sur A pour les définir.",
    "This is the font on screen now.":
        "C'est la police affichée actuellement.",
    "This is the theme on screen now.":
        "C'est le thème affiché actuellement.",
    "USB drive help":
        "Aide stockage USB",
    "Values of {1}: {2}. Press A to change them.":
        "Valeurs de {1} : {2}. Appuyez sur A pour les modifier.",
    "What's new":
        "Nouveautés",
    "What's new in RiftWii {1}":
        "Nouveautés de RiftWii {1}",
    "Which USB port is the adapter plugged into?":
        "Sur quel port USB l'adaptateur est-il branché ?",
    "Which port?":
        "Quel port ?",
    "USB controllers": "Manettes USB",
    "USB controllers: working": "Manettes USB : actives",
    "USB input devices":
        "Périphériques USB",
    "Wii Remote rumble":
        "Vibrations Télécommande Wii",
    "{1}: {2} ({3} digits)":
        "{1} : {2} ({3} chiffres)",
    "{1}: {2}. It is on.":
        "{1} : {2}. Activé.",
    "Your cIOS is out of date":
        "Votre cIOS n'est pas à jour",
    "IOS{1} is {2}. You're on an out-of-date cIOS, and this makes it harder to find out which bugs are causing what, so please update to the latest cIOS (d2x v11 beta3). Follow this guide: {3}":
        "L'IOS{1} est {2}. Votre cIOS n'est pas à jour, ce qui complique la recherche de la cause des bugs : mettez à jour vers le dernier cIOS (d2x v11 beta3). Suivez ce guide : {3}",
    "No cheat file yet, and the network is not up. Check the Wii's Internet settings, then choose Download.":
        "Aucun fichier de triche, et le réseau n'est pas actif. Vérifiez les paramètres Internet de la Wii, puis choisissez Télécharger.",
    "This cIOS can't start games":
        "Ce cIOS ne peut pas lancer de jeux",
    "The build has too many files to make an image of here (out of memory).":
        "La build a trop de fichiers pour en faire une image ici (mémoire insuffisante).",
    "Turns off the clock on Home.":
        "Désactive l'horloge sur le Menu Home.",
    "Nothing o'clock. The clock stays.":
        "Il est rien heure. L'horloge reste.",
    "USA":
        "États-Unis",
    "Europe":
        "Europe",
    "Japan":
        "Japon",
    "Korea":
        "Corée",
    "Taiwan":
        "Taïwan",
    "Not played yet":
        "Pas encore joué",
    "Played once":
        "Joué 1 fois",
    "Played {1} times":
        "Joué {1} fois",
    "Recent":
        "Récents",
    "Games":
        "Jeux",
    "Menu":
        "Menu",
    "Finding games":
        "Recherche des jeux",
    "Games on the SD card":
        "Jeux sur la carte SD",
    "Look for them":
        "Les chercher",
    "Don't look":
        "Ne pas chercher",
    "Don't look: the SD card is not searched for games, GameCube games included. For a setup with all its Wii games on a USB drive; packs, themes and saves on the card still work.":
        "Ne pas chercher : la carte SD n'est pas fouillée pour les jeux, GameCube compris. Pour tous les jeux Wii sur un disque USB ; packs, thèmes et sauvegardes de la carte fonctionnent toujours.",
    "Online":
        "En ligne",
    "More":
        "Plus",
    "Picture":
        "Image",
    "Other":
        "Autres",
    "A GameCube game goes in a folder of its own, as usb:/games/<its ID>/game.iso.":
        "Un jeu GameCube se met dans son propre dossier, en usb:/games/<son ID>/game.iso.",
    "This SD card ({1} GB) is too big for code builds. Make an SD image.":
        "Cette carte SD ({1} Go) est trop grande pour les builds de code. Créez une image SD.",
    "This won't work: this SD card is bigger than 32 GB ({1} GB, SDXC), and Brawl only reads SD cards up to 32 GB, so the build's files never load. Pick \"Make an SD image...\" under the build on the Mods page: the game then reads a small card inside a file on this one. Or copy the build to a 32 GB or smaller card.":
        "Impossible : cette carte SD dépasse 32 Go ({1} Go, SDXC) et Brawl ne lit que les cartes SD de 32 Go maximum, donc les fichiers de la build ne se chargent jamais. Choisissez « Créer une image SD... » sous la build, sur la page Mods : le jeu lit alors une petite carte contenue dans un fichier sur celle-ci. Ou copiez la build sur une carte de 32 Go ou moins.",
    "This won't work: code builds like Project+ read the SD card while you play, so the game can't be on the SD card too. Put it on a USB drive, use the disc, or pick \"Make an SD image...\" under the build on the Mods page.":
        "Impossible : les builds de code comme Project+ lisent la carte SD pendant la partie, donc le jeu ne peut pas aussi être sur la carte SD. Mettez-le sur un stockage USB, utilisez le disque ou choisissez « Créer une image SD... » sous la build, sur la page Mods.",
    "Make an SD image...":
        "Créer une image SD...",
    "RiftWii stopped while reading the Wii Menu's font last time, so it uses its own. Send a problem report so this can be fixed.":
        "RiftWii s'est arrêté pendant la lecture de la police du Menu Wii la dernière fois ; il utilise donc la sienne. Envoyez un rapport de problème pour que cela soit corrigé.",
    "Report sent: {1}":
        "Rapport envoyé : {1}",
    "SD image":
        "Image SD",
    "Looking at the build's files...":
        "Examen des fichiers de la build...",
    "No SD image made":
        "Aucune image SD créée",
    " and ":
        " et ",
    "RiftWii copies {1} into sd:/riftwii/{2} ({3}). The game then gets the image as its SD card, so it can be on the SD card too. This takes about {4} minutes.":
        "RiftWii copie {1} dans sd:/riftwii/{2} ({3}). Le jeu reçoit ensuite l'image comme carte SD, il peut donc être lui aussi sur la carte SD. Cela prend environ {4} minutes.",
    "It is saved in {1} parts, as a FAT32 card holds no file of 4 GB.":
        "Elle est enregistrée en {1} parties, car une carte FAT32 ne peut contenir aucun fichier de 4 Go.",
    "It replaces the {1} there now.":
        "Elle remplace le {1} déjà présent.",
    "Make an SD image?":
        "Créer une image SD ?",
    "Make it":
        "Créer",
    "The SD card is too fragmented":
        "La carte SD est trop fragmentée",
    "The free space on the SD card is too scattered. {1} would be written in more than {2} pieces, which is more than RiftWii can follow, so the game would not start from it. Free up space or format the SD card (copy its files off first), then try again. Or build it anyway.":
        "L'espace libre de la carte SD est trop dispersé. {1} serait écrite en plus de {2} morceaux, plus que RiftWii ne peut en suivre, donc le jeu ne démarrerait pas. Libérez de la place ou formatez la carte SD (copiez d'abord ses fichiers), puis réessayez. Ou créez-la quand même.",
    "Build anyway":
        "Créer quand même",
    "Making {1}":
        "Création de {1}",
    "Stop":
        "Arrêter",
    "{1} minutes left":
        "Encore {1} minutes",
    "{1} seconds left":
        "Encore {1} secondes",
    "Free space":
        "Espace libre",
    "Stopped. Nothing was kept.":
        "Arrêté. Rien n'a été conservé.",
    "{1} could not be made: {2}. Nothing was kept.":
        "Impossible de créer {1} : {2}. Rien n'a été conservé.",
    "GameCube":
        "GameCube",
    "Memory Card":
        "Carte mémoire",
    "Build and play":
        "Créer et jouer",
    "Stop making {1}?":
        "Arrêter de créer {1} ?",
    "What is made so far is deleted. It can be made again later, from the start.":
        "Ce qui a été créé jusqu'ici est supprimé. Il pourra être recréé plus tard, depuis le début.",
    "Keep going":
        "Continuer",
    "{1} can't be built":
        "Impossible de créer {1}",
    "It is built from {1}, and RiftWii cannot open it on the SD card any more. Put it back in sd:/games and try again.":
        "Il est créé à partir de {1}, et RiftWii ne peut plus l'ouvrir sur la carte SD. Remettez-le dans sd:/games et réessayez.",
    "Building it needs {1} free on the SD card, and only {2} is free. Free some space and press Start again.":
        "Le créer demande {1} de libre sur la carte SD, et il n'y a que {2}. Libérez de la place et appuyez de nouveau sur Démarrer.",
    "Build this game first?":
        "Créer d'abord ce jeu ?",
    "Build {1} from your {2}? This happens once.":
        "Créer {1} à partir de votre {2} ? Cela ne se fait qu'une fois.",
    "Needs {1}":
        "Il faut {1}",
    "Once only":
        "Une seule fois",
    "Build it":
        "Le créer",
    "Building {1}":
        "Création de {1}",
    "Reading {1} and writing {2}":
        "Lecture de {1} et écriture de {2}",
    "{1} not built":
        "{1} non créé",
    "Hold HOME and - for two seconds to leave the game.":
        "Maintenez HOME et - deux secondes pour quitter le jeu.",
    "Hold L, R, Z and Start for two seconds to leave the game.":
        "Maintenez L, R, Z et Start deux secondes pour quitter le jeu.",
    "{1}/{2}/{3}":
        "{2}/{1}/{3}",
    "Not for European games":
        "Pas pour les jeux européens",
    "Only with a component or HDMI cable: without one the picture stays black.":
        "Seulement avec un câble composante ou HDMI : sans, l'image reste noire.",
    "Turn on":
        "Activer",
    "Wii Remote and Nunchuk":
        "Wiimote et Nunchuk",
    "Wii Remote, held sideways":
        "Wiimote, tenue à l'horizontale",
    "GameCube controls: {1}":
        "Commandes GameCube : {1}",
    "Its buttons are the game's own, as on a GameCube.":
        "Ses boutons sont ceux du jeu, comme sur une GameCube.",
    "Stick":
        "Stick",
    "C-stick":
        "Stick C",
    "Saved {1}":
        "Enregistrée le {1}",
    "{1} of {2} blocks free":
        "{1} blocs libres sur {2}",
    "Working out the time left...":
        "Calcul du temps restant...",
    "Stop building {1}?":
        "Arrêter de créer {1} ?",
    "What is built so far is deleted. It can be built again later, from the start.":
        "Ce qui a été créé jusqu'ici est supprimé. Il pourra être recréé plus tard, depuis le début.",
    "{1} could not be built: {2}. Nothing was kept.":
        "Impossible de créer {1} : {2}. Rien n'a été conservé.",
    "About a minute":
        "Environ une minute",
    "About {1}-{2} minutes":
        "Environ {1} à {2} minutes",
    "The game stopped.":
        "Le jeu s'est arrêté.",
    "Press HOME or A to go back to RiftWii and send a problem report.":
        "Appuyez sur HOME ou A pour revenir à RiftWii et envoyer un rapport de problème.",
    "Press HOME or A to go back to the Homebrew Channel. RiftWii offers to send a problem report when it next starts.":
        "Appuyez sur HOME ou A pour revenir à la Chaîne Homebrew. RiftWii proposera d'envoyer un rapport de problème à son prochain démarrage.",
    "Press HOME or A to go back to the Wii Menu. RiftWii offers to send a problem report when it next starts.":
        "Appuyez sur HOME ou A pour revenir au Menu Wii. RiftWii proposera d'envoyer un rapport de problème à son prochain démarrage.",
    "Turn the Wii off and on again. RiftWii offers to send a problem report when it next starts.":
        "Éteignez la Wii puis rallumez-la. RiftWii proposera d'envoyer un rapport de problème à son prochain démarrage.",
    "Called from":
        "Appelé depuis",
    "Hold HOME for two seconds to leave the game.":
        "Maintenez HOME deux secondes pour quitter le jeu.",
    "1 block":
        "1 bloc",
    "{1} blocks":
        "{1} blocs",
    "Add a save":
        "Ajouter une sauvegarde",
    "Add a save from the SD card":
        "Ajouter une sauvegarde depuis la carte SD",
    "Restore an older save":
        "Restaurer une ancienne sauvegarde",
    "Go back to how your save was on a day you pick.":
        "Remettez votre sauvegarde dans l'état d'un jour de votre choix.",
    "Go back to how the shared memory card was on a day you pick, for every game on it.":
        "Remettez la carte mémoire partagée dans l'état d'un jour de votre choix, pour tous ses jeux.",
    "Press A to put this game's save back to how it was then.":
        "Appuyez sur A pour remettre la sauvegarde de ce jeu dans cet état.",
    "Press A to put the shared memory card back to how it was then, for every game on it.":
        "Appuyez sur A pour remettre la carte mémoire partagée dans cet état, pour tous ses jeux.",
    "Restore":
        "Restaurer",
    "Save restored":
        "Sauvegarde restaurée",
    "The memory card is as it was on {1}. The save from before is kept among the older saves, so you can go back to it.":
        "La carte mémoire est comme le {1}. La sauvegarde d'avant reste parmi les anciennes sauvegardes, pour pouvoir y revenir.",
    "Save not restored":
        "Sauvegarde non restaurée",
    "RiftWii could not read that copy.":
        "RiftWii n'a pas pu lire cette copie.",
    "That copy is damaged, so your save was not changed.":
        "Cette copie est endommagée, votre sauvegarde n'a donc pas changé.",
    "RiftWii could not keep a copy of the save as it is now, so it was not changed: {1}":
        "RiftWii n'a pas pu garder une copie de la sauvegarde actuelle, elle n'a donc pas changé : {1}",
    "RiftWii could not write the memory card: {1}":
        "RiftWii n'a pas pu écrire la carte mémoire : {1}",
    "Memory card full":
        "Carte pleine",
    "Restore this save?":
        "Restaurer cette sauvegarde ?",
    "Your save goes back to how it was on {1}. Your save as it is now is kept as a copy first, so you can come back to it.":
        "Votre sauvegarde revient à son état du {1}. Une copie de la sauvegarde actuelle est gardée avant, pour pouvoir y revenir.",
    "Every game's save on the shared memory card goes back to how it was on {1}. How they are now is kept as a copy first, so you can come back to them.":
        "Les sauvegardes de tous les jeux de la carte mémoire partagée reviennent à leur état du {1}. Une copie de leur état actuel est gardée avant, pour pouvoir y revenir.",
    "(before you restored)":
        "(avant restauration)",
    "1 save":
        "1 sauvegarde",
    "{1} saves":
        "{1} sauvegardes",
    "RiftWii keeps a copy each time you start the game.":
        "RiftWii garde une copie à chaque lancement du jeu.",
    "Bring your Dolphin saves":
        "Récupérer vos sauvegardes Dolphin",
    "Copy every save from Dolphin's GC folder in one go.":
        "Copie d'un coup toutes les sauvegardes du dossier GC de Dolphin.",
    "To bring all of Dolphin's saves at once, copy its GC folder (in Dolphin: File > Open User Folder) to {1}.":
        "Pour récupérer d'un coup toutes les sauvegardes de Dolphin, copiez son dossier GC (dans Dolphin : File > Open User Folder) dans {1}.",
    "Added: {1}. Already on the card, so skipped: {2}.":
        "Ajoutées : {1}. Déjà sur la carte, donc ignorées : {2}.",
    "Could not be used: {1}.":
        "Inutilisables : {1}.",
    "The memory card is full, so the rest did not fit.":
        "La carte mémoire est pleine, le reste n'a donc pas tenu.",
    "No saves from Dolphin":
        "Aucune sauvegarde Dolphin",
    "RiftWii found no saves for this memory card in {1}. Copy Dolphin's GC folder there (in Dolphin: File > Open User Folder, then GC): it holds the USA, EUR and JAP folders.":
        "RiftWii n'a trouvé aucune sauvegarde pour cette carte mémoire dans {1}. Copiez-y le dossier GC de Dolphin (dans Dolphin : File > Open User Folder, puis GC) : il contient les dossiers USA, EUR et JAP.",
    "Bring your Dolphin saves?":
        "Récupérer vos sauvegardes Dolphin ?",
    "RiftWii found {1} files in Dolphin's folder. Their saves are copied to this memory card, and the ones it has already are left alone. The card is kept as a copy first, so Restore an older save can undo it.":
        "RiftWii a trouvé {1} fichiers dans le dossier de Dolphin. Leurs sauvegardes sont copiées sur cette carte mémoire, et celles qu'elle a déjà restent telles quelles. La carte est d'abord copiée, donc Restaurer une ancienne sauvegarde peut tout annuler.",
    "Bring them":
        "Les récupérer",
    "Saves not brought":
        "Sauvegardes non récupérées",
    "RiftWii could not keep a copy of the memory card, so it was not changed: {1}":
        "RiftWii n'a pas pu garder une copie de la carte mémoire, elle n'a donc pas été modifiée : {1}",
    "Nothing new to add":
        "Rien de nouveau à ajouter",
    "Dolphin saves brought":
        "Sauvegardes Dolphin récupérées",
    "Some files were left out because there were too many.":
        "Certains fichiers ont été laissés de côté, car il y en avait trop.",
    "Some files will be left out because there are too many.":
        "Certains fichiers seront laissés de côté, car il y en a trop.",
    "Shared Memory Card":
        "Carte mémoire partagée",
    "The shared memory card is made the first time a game that uses it starts: {1}.":
        "La carte mémoire partagée est créée au premier lancement d'un jeu qui l'utilise : {1}.",
    "Memory card":
        "Carte mémoire",
    "About this":
        "À propos",
    "Save to this game's SD card, a shared SD card, or a real card in slot A (original Wii only).": "Sauvegardez sur la carte SD du jeu, une SD partagée ou une carte réelle dans le port A (Wii originale uniquement).",
    "Switching copies no saves: they stay on the other card. Move them with Copy to the SD card and Add a save from the SD card on the Saves page. Japanese games have a shared card of their own.":
        "Changer ne copie aucune sauvegarde : elles restent sur l'autre carte. Déplacez-les avec Copier sur la carte SD et Ajouter une sauvegarde depuis la carte SD dans la page des sauvegardes. Les jeux japonais ont leur propre carte partagée.",
    "Switch":
        "Changer",
    "Shared":
        "Partagée",
    "This game's own":
        "Propre à ce jeu",
    "Adds a .gci save file from {1}.":
        "Ajoute un fichier de sauvegarde .gci depuis {1}.",
    "As a save file for Dolphin":
        "En fichier de sauvegarde, pour Dolphin",
    "Copy to the SD card":
        "Copier sur la carte SD",
    "Delete":
        "Supprimer",
    "Delete {1}?":
        "Supprimer {1} ?",
    "From this memory card":
        "De cette carte mémoire",
    "It is gone from the memory card for good. Copy it to the SD card first to keep it.":
        "Elle disparaît de la carte mémoire pour de bon. Copiez-la d'abord sur la carte SD pour la garder.",
    "Keep it":
        "La garder",
    "Memory card damaged":
        "Carte mémoire endommagée",
    "Memory card not changed":
        "Carte mémoire inchangée",
    "No memory card yet":
        "Pas encore de carte mémoire",
    "No saves on the SD card":
        "Aucune sauvegarde sur la carte SD",
    "Press A to add this save to the memory card.":
        "Appuyez sur A pour ajouter cette sauvegarde à la carte mémoire.",
    "Press A to see its saves.":
        "Appuyez sur A pour voir ses sauvegardes.",
    "Put .gci save files (from Dolphin, Nintendont or another card) in {1}, then try again.":
        "Placez des fichiers de sauvegarde .gci (de Dolphin, de Nintendont ou d'une autre carte) dans {1}, puis réessayez.",
    "Save copied":
        "Sauvegarde copiée",
    "Save not added":
        "Sauvegarde non ajoutée",
    "Save not copied":
        "Sauvegarde non copiée",
    "Save not deleted":
        "Sauvegarde non supprimée",
    "This game's memory card is made the first time the game starts: {1}.":
        "La carte mémoire de ce jeu est créée au premier lancement du jeu : {1}.",
    "This save is damaged: its blocks do not add up. It can only be deleted.":
        "Cette sauvegarde est endommagée : ses blocs ne correspondent pas. Elle ne peut qu'être supprimée.",
    "It is {1}.":
        "C'est {1}.",
    "RiftWii cannot read {1}: it is damaged or is not a GameCube memory card.":
        "RiftWii ne peut pas lire {1} : elle est endommagée ou ce n'est pas une carte mémoire GameCube.",
    "RiftWii could not read {1}.":
        "RiftWii n'a pas pu lire {1}.",
    "RiftWii could not write {1}.":
        "RiftWii n'a pas pu écrire {1}.",
    "Not made yet":
        "Pas encore créé",
    "A GameCube game goes in a folder of its own in games, as games/<its ID>/game.iso, on the SD card or USB drive.":
        "Un jeu GameCube se met dans son propre dossier de games, en games/<son ID>/game.iso, sur la carte SD ou le stockage USB.",
    "Loading speed":
        "Chargement",
    "Fast":
        "Rapide",
    "As on a GameCube (slower)":
        "Comme sur une GameCube (plus lente)",
    "480p picture":
        "Image en 480p",
    "On (480p)":
        "Activé (480p)",
    "Widescreen":
        "Écran large",
    "16:9 isn't available for this game yet.":
        "Le 16:9 n'est pas encore disponible pour ce jeu.",
    "Not for this game":
        "Pas pour ce jeu",
    "Controls":
        "Commandes",
    "SD image made":
        "Image SD créée",
    "{1} is in sd:/riftwii, and the build in it is turned on: the game gets the image as its SD card.":
        "{1} se trouve dans sd:/riftwii et la build qu'elle contient est activée : le jeu reçoit l'image comme carte SD.",
    "Remove from the list":
        "Retirer de la liste",
    "Add a code build...":
        "Ajouter une build de code...",
    "..  (up a folder)":
        "..  (dossier parent)",
    "Pick":
        "Choisir",
    "Nothing here":
        "Rien ici",
    "Add a code build":
        "Ajouter une build de code",
    "Achievement unlocked: License Enthusiast":
        "Succès débloqué : Passionné de licences",
    "Congratulations! You read all 5,644 words of the GNU GPL, version 3. Are you really that bored? Respect to the developers whose work RiftWii builds on: every one of you is credited above. The GPL is there to protect people who share their code, not to be waved around only when it's handy for picking a fight. Your reward: absolutely nothing, as the license says (\"WITHOUT ANY WARRANTY\").":
        "Félicitations ! Vous avez lu les 5 644 mots de la GNU GPL, version 3. Vous vous ennuyez à ce point ? Respect aux développeurs dont le travail sert de base à RiftWii : chacun d'entre vous est crédité ci-dessus. La GPL est là pour protéger ceux qui partagent leur code, pas pour être brandie seulement quand ça arrange pour chercher la bagarre. Votre récompense : absolument rien, comme le dit la licence (« WITHOUT ANY WARRANTY »).",
    "Fair enough":
        "D'accord",
    "Only a build in a folder can go into an image.":
        "Seule une build dans un dossier peut aller dans une image.",
    "The build cannot go into an image: {1}.":
        "La build ne peut pas aller dans une image : {1}.",
    "The image needs {1} on the SD card and {2} is free. Make room (or use a bigger card) and try again.":
        "L'image a besoin de {1} sur la carte SD et {2} sont libres. Faites de la place (ou utilisez une carte plus grande) et réessayez.",
    "Cannot replace {1}.":
        "Impossible de remplacer {1}.",
    "{1} has folders too deep to copy.":
        "{1} contient des dossiers trop profonds pour être copiés.",
    "Cannot read sd:{1}.":
        "Impossible de lire sd:{1}.",
    "The build has more than {1} files.":
        "La build contient plus de {1} fichiers.",
    "Update the RiftWii channel":
        "Mettez à jour la chaîne RiftWii",
    "Your RiftWii channel on the Wii Menu is version {1}, and this RiftWii needs version {2}: it shows each step while it starts, and an error instead of freezing. RiftWii can't be used until the channel is updated.":
        "Votre chaîne RiftWii du Menu Wii est en version {1}, et ce RiftWii a besoin de la version {2} : elle affiche chaque étape au démarrage, et une erreur au lieu de se figer. RiftWii ne peut pas être utilisé tant que la chaîne n'est pas mise à jour.",
    "The installer opens, then brings you back here.":
        "L'installateur s'ouvre, puis vous ramène ici.",
    "RiftWii can't update it from here: {1}.":
        "RiftWii ne peut pas la mettre à jour d'ici : {1}.",
    "Update now":
        "Mettre à jour",
    "Check again":
        "Vérifier à nouveau",
    "Exit RiftWii":
        "Quitter RiftWii",
    "The RiftWii channel needs updating. Its new installer is still downloading; RiftWii asks you to install it at the next start.":
        "La chaîne RiftWii doit être mise à jour. Son nouvel installateur est encore en téléchargement ; RiftWii vous demandera de l'installer au prochain démarrage.",
    "Reset all settings":
        "Réinitialiser tous les paramètres",
    "Reset":
        "Réinitialiser",
    "Reset all settings?":
        "Réinitialiser tous les paramètres ?",
    "This game's data was removed from the Wii, so it can't start.":
        "Les données de ce jeu ont été effacées de la Wii, il ne peut donc pas démarrer.",
    "Install WAD files":
        "Installer des fichiers WAD",
    "{1} found":
        "{1} trouvés",
    "Installs the .wad files in the wad folder of the SD card into the emulated NAND where USB Loader GX keeps its channels, and lists them on Home. The Wii itself is not changed.":
        "Installe les fichiers .wad du dossier wad de la carte SD dans la NAND émulée où USB Loader GX garde ses chaînes, et les affiche dans l'Accueil. La Wii elle-même ne change pas.",
    "No .wad files in the wad folder of the SD card.":
        "Aucun fichier .wad dans le dossier wad de la carte SD.",
    "Install {1} WAD file(s) into {2}? The Wii itself is not changed.":
        "Installer {1} fichier(s) WAD dans {2} ? La Wii elle-même ne change pas.",
    "Install":
        "Installer",
    "Installing WAD files":
        "Installation des fichiers WAD",
    "{1} of {2}: {3}":
        "{1} sur {2} : {3}",
    "Installed {1} of {2}. They are on Home now.":
        "{1} sur {2} installés. Ils sont maintenant dans l'Accueil.",
    "Not installed: {1}. The reasons are in sd:/riftwii/session.log.":
        "Non installés : {1}. Les raisons sont dans sd:/riftwii/session.log.",
    "The emulated NAND folder can't be used: {1}":
        "Le dossier de la NAND émulée ne peut pas être utilisé : {1}",
    "Wii channels":
        "Chaînes Wii",
    "Memory for RiftWii's extras":
        "Mémoire pour les extras de RiftWii",
    "about {1} KB":
        "environ {1} Ko",
    "(a lot)":
        "(beaucoup)",
    "RVZ and mods":
        "RVZ et mods",
    "mods":
        "mods",
    "saves on the card":
        "sauvegardes sur la carte",
    "SD card for the game":
        "carte SD pour le jeu",
    "crash recorder":
        "enregistreur de plantages",
    "screenshots":
        "captures",
    "About this game":
        "À propos de ce jeu",
    "Wii Remote":
        "Wiimote",
    "Nunchuk":
        "Nunchuk",
    "Wii U Pro Controller":
        "Manette Pro Wii U",
    "Classic Controller":
        "Manette Classique",
    "GameCube controller":
        "Manette GameCube",
    "Balance Board":
        "Balance Board",
    "Wii MotionPlus":
        "Wii MotionPlus",
    "Wii Wheel":
        "Wii Wheel",
    "Wii Zapper":
        "Wii Zapper",
    "Microphone (Wii Speak)":
        "Micro (Wii Speak)",
    "USB keyboard":
        "Clavier USB",
    "Nintendo DS":
        "Nintendo DS",
    "Guitar":
        "Guitare",
    "Drums":
        "Batterie",
    "Dance mat":
        "Tapis de danse",
    "uDraw tablet":
        "Tablette uDraw",
    "January":
        "janvier",
    "February":
        "février",
    "March":
        "mars",
    "April":
        "avril",
    "May":
        "mai",
    "June":
        "juin",
    "July":
        "juillet",
    "August":
        "août",
    "September":
        "septembre",
    "October":
        "octobre",
    "November":
        "novembre",
    "December":
        "décembre",
    "{1} {2}, {3}":
        "{2} {1} {3}",
    "Downloading game details":
        "Téléchargement des infos des jeux",
    "No game details":
        "Pas d'infos sur le jeu",
    "Could not download them: {1}":
        "Téléchargement impossible : {1}",
    "Reading game details...":
        "Lecture des infos des jeux...",
    "Once for all your games: next time they open at once.":
        "Une seule fois pour tous vos jeux : la prochaine fois, ils s'ouvrent aussitôt.",
    "No details for this game":
        "Aucune info pour ce jeu",
    "GameTDB's database does not list {1}.":
        "La base de GameTDB ne contient pas {1}.",
    "Could not read them: {1}":
        "Lecture impossible : {1}",
    "No game details yet":
        "Pas encore d'infos sur les jeux",
    "Download game details?":
        "Télécharger les infos des jeux ?",
    "They come from GameTDB's database of every Wii game: about 3 MB, kept on the SD card. Download it now?":
        "Elles viennent de la base GameTDB de tous les jeux Wii : environ 3 Mo, gardés sur la carte SD. La télécharger maintenant ?",
    "Players":
        "Joueurs",
    "1 player":
        "1 joueur",
    "1 to {1} players":
        "De 1 à {1} joueurs",
    "Needed to play":
        "Nécessaire pour jouer",
    "Also works with":
        "Fonctionne aussi avec",
    "Connected":
        "Connectée",
    "Not connected":
        "Non connectée",
    "Story":
        "Histoire",
    "Game details of {1}":
        "Infos du {1}",
    "From GameTDB, the database of Wii games its community keeps.":
        "De GameTDB, la base des jeux Wii tenue par sa communauté.",
    "Select":
        "Choisir",
    "Controllers":
        "Manettes",
    "Game settings":
        "Paramètres du jeu",
    "Mods on: {1}":
        "Mods activés : {1}",
    "{1} changed":
        "{1} modifiés",
    "About":
        "À propos",
    "Drives":
        "Supports",
    "Home":
        "Accueil",
    "Options":
        "Options",
    "Released":
        "Sortie",
    "Genre":
        "Genre",
    "Made by":
        "Créé par",
    "Developer":
        "Développeur",
    "Publisher":
        "Éditeur",
    "Up to {1} players":
        "Jusqu'à {1} joueurs",
    "Pages at the sides":
        "Pages sur les côtés",
    "Could not save the tiles to the SD card.":
        "Impossible d'enregistrer les tuiles sur la carte SD.",
    "The tile needs a name.":
        "La tuile a besoin d'un nom.",
    "This game has {1} tiles already, as many as it can have.":
        "Ce jeu a déjà {1} tuiles, le maximum possible.",
    "Home has {1} extra tiles already, as many as it can have.":
        "L'accueil a déjà {1} tuiles en plus, le maximum possible.",
    "This game has no ID to keep its tile under.":
        "Ce jeu n'a pas d'ID sous lequel ranger sa tuile.",
    "Could not save the tile's mods to the SD card.":
        "Impossible d'enregistrer les mods de la tuile sur la carte SD.",
    "This tile is not on the list any more.":
        "Cette tuile n'est plus dans la liste.",
    "Shift":
        "Maj",
    "Make a Home tile with these mods...":
        "Créer une tuile d'accueil avec ces mods...",
    "Rename this tile...":
        "Renommer cette tuile...",
    "GameTDB entry": "Fiche GameTDB",
    "Current entry": "Fiche actuelle",
    "Type an ID": "Saisir un code",
    "Use the tile's name to look for a match.": "Cherche une fiche d'après le nom de la tuile.",
    "Use the tile's name to look for a match. Now: {1}": "Cherche une fiche d'après le nom de la tuile. Maintenant : {1}",
    "Enter six letters or numbers.": "Saisissez six lettres ou chiffres.",
    "This ID is not in the GameTDB data on the SD card.": "Ce code ne figure pas dans les données GameTDB de la carte SD.",
    "Remove this tile from Home":
        "Retirer cette tuile de l'accueil",
    "Puts this game on Home again as a tile of its own, which starts it with the mods and settings set here.":
        "Remet ce jeu sur l'accueil comme une tuile à part, qui le lance avec les mods et réglages choisis ici.",
    "This page is the \"{1}\" tile's: what is changed here is changed for it only.":
        "Cette page est celle de la tuile \"{1}\" : ce qui change ici ne change que pour elle.",
    "Takes the \"{1}\" tile off Home. The game and its mods stay.":
        "Retire la tuile \"{1}\" de l'accueil. Le jeu et ses mods restent.",
    "Rename the tile":
        "Renommer la tuile",
    "Name the new tile":
        "Nom de la nouvelle tuile",
    "Renamed \"{1}\".":
        "Nouveau nom : \"{1}\".",
    "\"{1}\" is on Home now: its tile starts the game with these mods. Its own picture can go in sd:/riftwii/profiles/{2}.png.":
        "\"{1}\" est sur l'accueil : sa tuile lance le jeu avec ces mods. Son image peut aller dans sd:/riftwii/profiles/{2}.png.",
    "Remove this tile?":
        "Retirer cette tuile ?",
    "\"{1}\" goes from Home, with its own mods and settings, and its picture in sd:/riftwii/profiles if it has one. The game and its mods stay.":
        "\"{1}\" quitte l'accueil, avec ses propres mods et réglages, et son image dans sd:/riftwii/profiles si elle en a une. Le jeu et ses mods restent.",
    "Removed \"{1}\". This page is the game's own again.":
        "\"{1}\" retirée. Cette page est de nouveau celle du jeu.",
    "The game did not start: {1}":
        "Le jeu n'a pas démarré : {1}",
    "A part of RiftWii is missing (the {1} add-on). Update RiftWii again.":
        "Une partie de RiftWii est manquante (le module {1}). Mettez RiftWii à jour à nouveau.",
    "A part of RiftWii is damaged (the {1} add-on). Update RiftWii again.":
        "Une partie de RiftWii est endommagée (le module {1}). Mettez RiftWii à jour à nouveau.",
    "A part of RiftWii couldn't be used (the {1} add-on). Update RiftWii again.":
        "Une partie de RiftWii n'a pas pu être utilisée (le module {1}). Mettez RiftWii à jour à nouveau.",
    "The {1} add-on is from a different RiftWii ({2}, this one is {3}). Update RiftWii again.":
        "Le module {1} vient d'un autre RiftWii ({2}, celui-ci est {3}). Mettez RiftWii à jour à nouveau.",
    "There was not enough memory for the {1} add-on. Restart RiftWii and try again.":
        "Il n'y avait pas assez de mémoire pour le module {1}. Redémarrez RiftWii et réessayez.",
    "The {1} add-on did not start. Send a problem report so this can be fixed.":
        "Le module {1} n'a pas démarré. Envoyez un rapport de problème pour que cela soit corrigé.",
    "Sharper picture":
        "Image plus nette",
    "Off (as made)":
        "Désactivé (d'origine)",
    "Turns off the soft blur some games add.":
        "Retire le léger flou que certains jeux ajoutent.",
    "Game speed":
        "Vitesse du jeu",
    "Smoother (60 Hz)":
        "Plus fluide (60 Hz)",
    "As made (50 Hz)":
        "D'origine (50 Hz)",
    "There is not enough memory to copy this card. Nothing was copied.": "La mémoire disponible ne suffit pas pour copier cette carte. Rien n'a été copié.",
}

# Languages kept in tables of their own: written after LANGS, every msgid
# of T with its text here (an empty msgstr, English on screen, when none).
# Real GameCube memory cards: the saves tools and slot-A launch choice.
T.update({
    'Real card in slot A': ('Tarjeta real en la ranura A', 'スロットAの実物カード', 'Cartão real no slot A', 'Scheda reale nello slot A'),
    'Copy from a memory card in the Wii': ('Copiar de una tarjeta de memoria de Wii', 'Wiiのメモリーカードからコピー', 'Copiar de um cartão de memória no Wii', 'Copia da una scheda di memoria nel Wii'),
    'Save a copy of the whole card': ('Guardar una copia de toda la tarjeta', 'カード全体をコピーして保存', 'Salvar uma cópia do cartão inteiro', 'Salva una copia di tutta la scheda'),
    'Choose the slot holding the memory card.': ('Elige la ranura donde está la tarjeta de memoria.', 'メモリーカードが入っているスロットを選んでください。', 'Escolha o slot que contém o cartão de memória.', 'Scegli lo slot che contiene la scheda di memoria.'),
    'Slot A': ('Ranura A', 'スロットA', 'Slot A', 'Slot A'),
    'Slot B': ('Ranura B', 'スロットB', 'Slot B', 'Slot B'),
    "Choose which saves to copy. Nothing is written to the card.": (
        "Elige qué partidas copiar. No se escribe nada en la tarjeta.",
        "コピーするセーブを選びます。カードには何も書き込みません。",
        "Escolha quais saves copiar. Nada é gravado no cartão.",
        "Scegli quali salvataggi copiare. Sulla scheda non viene scritto nulla.",
    ),
    "This game's saves": ('Partidas de este juego', 'このゲームのセーブ', 'Saves deste jogo', 'Salvataggi di questo gioco'),
    'Every save': ('Todas las partidas', 'すべてのセーブ', 'Todos os saves', 'Tutti i salvataggi'),
    'Copy': ('Copiar', 'コピー', 'Copiar', 'Copia'),
    "Copy {1} saves and the whole card to sd:/riftwii/gc/backups/real/? Nothing is written to the card.": (
        "¿Copiar {1} partidas y toda la tarjeta a sd:/riftwii/gc/backups/real/? No se escribe nada en la tarjeta.",
        "{1}個のセーブとカード全体をsd:/riftwii/gc/backups/real/にコピーしますか？カードには何も書き込みません。",
        "Copiar {1} saves e o cartão inteiro para sd:/riftwii/gc/backups/real/? Nada é gravado no cartão.",
        "Copiare {1} salvataggi e tutta la scheda in sd:/riftwii/gc/backups/real/? Sulla scheda non viene scritto nulla.",
    ),
    'Copied to {1}.': ('Copia guardada en {1}.', '{1}にコピーしました。', 'Copiado para {1}.', 'Copiato in {1}.'),
    'Found {1} matching saves. Destination: {2}.': ('Se encontraron {1} partidas coincidentes. Destino: {2}.', '対象のセーブは{1}個です。コピー先：{2}。', 'Encontrados {1} saves correspondentes. Destino: {2}.', 'Trovati {1} salvataggi corrispondenti. Destinazione: {2}.'),
    'To copy: {1}. Already present: {2}. Unusable: {3}.': ('Por copiar: {1}. Ya presentes: {2}. No utilizables: {3}.', 'コピー予定：{1}個。コピー済み：{2}個。使用不可：{3}個。', 'A copiar: {1}. Já presentes: {2}. Inutilizáveis: {3}.', 'Da copiare: {1}. Già presenti: {2}. Inutilizzabili: {3}.'),
    'No memory card was found in this slot. Check slot A or slot B.': ('No se encontró una tarjeta en esta ranura. Comprueba la ranura A o B.', 'このスロットにメモリーカードがありません。スロットAかBを確認してください。', 'Nenhum cartão encontrado neste slot. Verifique o slot A ou B.', 'Nessuna scheda trovata in questo slot. Controlla lo slot A o B.'),
    'This card uses the other text encoding. Japanese and Western cards cannot be mixed.': ('Esta tarjeta usa la otra codificación de texto. No se pueden mezclar tarjetas japonesas y occidentales.', 'このカードは文字コードが異なります。日本と欧米のカードは一緒に使えません。', 'Este cartão usa outra codificação de texto. Cartões japoneses e ocidentais não podem ser misturados.', "Questa scheda usa l'altra codifica del testo. Le schede giapponesi e occidentali non possono essere mescolate."),
    'The memory card is unformatted or damaged. It was left unchanged.': ('La tarjeta no tiene formato o está dañada. No se ha modificado.', 'メモリーカードが未初期化か破損しています。変更していません。', 'O cartão não está formatado ou está danificado. Ele não foi alterado.', 'La scheda non è formattata o è danneggiata. Non è stata modificata.'),
    'The memory card could not be read. It may have changed or been removed. Nothing was copied.': ('No se pudo leer la tarjeta. Puede haberse cambiado o retirado. No se ha copiado nada.', 'メモリーカードを読み込めません。交換されたか抜かれた可能性があります。コピーしていません。', 'Não foi possível ler o cartão. Ele pode ter sido trocado ou removido. Nada foi copiado.', 'Impossibile leggere la scheda. Potrebbe essere stata cambiata o rimossa. Nulla è stato copiato.'),
    'The SD image is damaged or uses the other text encoding. Nothing was copied.': ('La imagen de SD está dañada o usa la otra codificación de texto. No se ha copiado nada.', 'SDのイメージが破損しているか文字コードが異なります。コピーしていません。', 'A imagem no SD está danificada ou usa outra codificação. Nada foi copiado.', "L'immagine su SD è danneggiata o usa l'altra codifica. Nulla è stato copiato."),
    'Copy failed. The card in the Wii was left unchanged.': ('La copia falló. La tarjeta de Wii no se ha modificado.', 'コピーできませんでした。Wiiのカードは変更していません。', 'A cópia falhou. O cartão no Wii não foi alterado.', 'Copia non riuscita. La scheda nel Wii non è stata modificata.'),
    "Nothing is written to the card. Copies go to the SD card.": (
        "No se escribe nada en la tarjeta. Las copias van a la tarjeta SD.",
        "カードには何も書き込みません。コピーはSDカードに保存します。",
        "Nada é gravado no cartão. As cópias vão para o cartão SD.",
        "Sulla scheda non viene scritto nulla. Le copie vanno sulla scheda SD.",
    ),
    "Use SD card": ('Usar tarjeta SD', 'SDカードを使う', 'Usar cartão SD', 'Usa scheda SD'),
    "Use slot B": ('Usar ranura B', 'スロットBを使う', 'Usar slot B', 'Usa slot B'),
    "Slot A is empty, but there is a memory card in slot B. Play with the card in slot B? RiftWii will remember this for this game.": ('La ranura A está vacía, pero hay una tarjeta de memoria en la ranura B. ¿Jugar con la tarjeta de la ranura B? RiftWii lo recordará para este juego.',
           'スロットAは空ですが、スロットBにメモリーカードがあります。スロットBのカードで遊びますか？このゲームではこの選択が保存されます。',
           'O slot A está vazio, mas há um cartão de memória no slot B. Jogar com o cartão do slot B? O RiftWii vai lembrar disso para este jogo.',
           "Lo slot A è vuoto, ma c'è una scheda di memoria nello slot B. Giocare con la scheda dello slot B? RiftWii lo ricorderà per questo gioco."),
    "The memory card in slot {1} could not be read. Check that it is pushed all the way in, or use the SD card for now.": ('No se pudo leer la tarjeta de memoria de la ranura {1}. Comprueba que esté bien metida o usa la tarjeta SD por ahora.',
           'スロット{1}のメモリーカードを読めませんでした。奥までしっかり差し込んでください。今はSDカードも使えます。',
           'Não foi possível ler o cartão de memória do slot {1}. Verifique se está bem encaixado ou use o cartão SD por enquanto.',
           'Impossibile leggere la scheda di memoria nello slot {1}. Controlla che sia inserita fino in fondo o usa la scheda SD per ora.'),
    'Wii U has no GameCube memory card slots.': ('Wii U no tiene ranuras para tarjetas de memoria de GameCube.', 'Wii Uにはゲームキューブのメモリーカードスロットがありません。', 'O Wii U não tem slots para cartões de memória do GameCube.', 'Wii U non ha slot per schede di memoria GameCube.'),
})
KO.update({
    'Real card in slot A': '슬롯 A의 실제 카드',
    'Copy from a memory card in the Wii': 'Wii의 메모리 카드에서 복사',
    'Save a copy of the whole card': '카드 전체 사본 저장',
    'Choose the slot holding the memory card.': '메모리 카드가 있는 슬롯을 선택하세요.',
    'Slot A': '슬롯 A',
    'Slot B': '슬롯 B',
    "Choose which saves to copy. Nothing is written to the card.": "복사할 저장 데이터를 선택하세요. 카드에는 아무것도 쓰지 않습니다.",
    "This game's saves": '이 게임의 저장 데이터',
    'Every save': '모든 저장 데이터',
    'Copy': '복사',
    "Copy {1} saves and the whole card to sd:/riftwii/gc/backups/real/? Nothing is written to the card.": "{1}개의 저장 데이터와 카드 전체를 sd:/riftwii/gc/backups/real/에 복사할까요? 카드에는 아무것도 쓰지 않습니다.",
    'Copied to {1}.': '{1}에 복사했습니다.',
    'Found {1} matching saves. Destination: {2}.': '일치하는 저장 데이터 {1}개를 찾았습니다. 대상: {2}.',
    'To copy: {1}. Already present: {2}. Unusable: {3}.': '복사 예정: {1}. 이미 있음: {2}. 사용 불가: {3}.',
    'No memory card was found in this slot. Check slot A or slot B.': '이 슬롯에서 메모리 카드를 찾지 못했습니다. 슬롯 A 또는 B를 확인하세요.',
    'This card uses the other text encoding. Japanese and Western cards cannot be mixed.': '이 카드는 다른 문자 인코딩을 사용합니다. 일본과 서양 카드를 혼합할 수 없습니다.',
    'The memory card is unformatted or damaged. It was left unchanged.': '메모리 카드가 포맷되지 않았거나 손상되었습니다. 변경하지 않았습니다.',
    'The memory card could not be read. It may have changed or been removed. Nothing was copied.': '메모리 카드를 읽지 못했습니다. 교체되거나 제거되었을 수 있습니다. 복사하지 않았습니다.',
    'The SD image is damaged or uses the other text encoding. Nothing was copied.': 'SD 이미지가 손상되었거나 다른 문자 인코딩을 사용합니다. 복사하지 않았습니다.',
    'Copy failed. The card in the Wii was left unchanged.': '복사에 실패했습니다. Wii의 카드는 변경하지 않았습니다.',
    "Nothing is written to the card. Copies go to the SD card.": "카드에는 아무것도 쓰지 않습니다. 복사본은 SD 카드에 저장됩니다.",
    "Use SD card": 'SD 카드 사용',
    "Use slot B": '슬롯 B 사용',
    "Slot A is empty, but there is a memory card in slot B. Play with the card in slot B? RiftWii will remember this for this game.": '슬롯 A는 비어 있지만 슬롯 B에 메모리 카드가 있습니다. 슬롯 B의 카드로 플레이할까요? 이 게임에서는 이 선택이 저장됩니다.',
    "The memory card in slot {1} could not be read. Check that it is pushed all the way in, or use the SD card for now.": '슬롯 {1}의 메모리 카드를 읽을 수 없습니다. 끝까지 꽂혀 있는지 확인하거나 지금은 SD 카드를 사용하세요.',
    'Wii U has no GameCube memory card slots.': 'Wii U에는 게임큐브 메모리 카드 슬롯이 없습니다.',
})
FR.update({
    'Real card in slot A': 'Carte réelle dans le port A',
    'Copy from a memory card in the Wii': 'Copier depuis une carte mémoire dans la Wii',
    'Save a copy of the whole card': 'Sauvegarder toute la carte',
    'Choose the slot holding the memory card.': 'Choisissez le port contenant la carte mémoire.',
    'Slot A': 'Port A',
    'Slot B': 'Port B',
    "Choose which saves to copy. Nothing is written to the card.": "Choisissez les sauvegardes à copier. Rien n'est écrit sur la carte.",
    "This game's saves": 'Sauvegardes de ce jeu',
    'Every save': 'Toutes les sauvegardes',
    'Copy': 'Copier',
    "Copy {1} saves and the whole card to sd:/riftwii/gc/backups/real/? Nothing is written to the card.": "Copier {1} sauvegardes et toute la carte vers sd:/riftwii/gc/backups/real/ ? Rien n'est écrit sur la carte.",
    'Copied to {1}.': 'Copié vers {1}.',
    'Found {1} matching saves. Destination: {2}.': '{1} sauvegardes correspondantes trouvées. Destination : {2}.',
    'To copy: {1}. Already present: {2}. Unusable: {3}.': 'À copier : {1}. Déjà présentes : {2}. Inutilisables : {3}.',
    'No memory card was found in this slot. Check slot A or slot B.': 'Aucune carte mémoire dans ce port. Vérifiez le port A ou B.',
    'This card uses the other text encoding. Japanese and Western cards cannot be mixed.': "Cette carte utilise l'autre encodage. Les cartes japonaises et occidentales ne peuvent pas être mélangées.",
    'The memory card is unformatted or damaged. It was left unchanged.': 'La carte mémoire est non formatée ou endommagée. Elle reste inchangée.',
    'The memory card could not be read. It may have changed or been removed. Nothing was copied.': "Impossible de lire la carte. Elle a peut-être été changée ou retirée. Rien n'a été copié.",
    'The SD image is damaged or uses the other text encoding. Nothing was copied.': "L'image SD est endommagée ou utilise l'autre encodage. Rien n'a été copié.",
    'Copy failed. The card in the Wii was left unchanged.': 'Échec de la copie. La carte dans la Wii reste inchangée.',
    "Nothing is written to the card. Copies go to the SD card.": "Rien n'est écrit sur la carte. Les copies vont sur la carte SD.",
    "Use SD card": 'Utiliser la carte SD',
    "Use slot B": 'Utiliser le port B',
    "Slot A is empty, but there is a memory card in slot B. Play with the card in slot B? RiftWii will remember this for this game.": "Le port A est vide, mais une carte mémoire se trouve dans le port B. Jouer avec la carte du port B ? RiftWii s'en souviendra pour ce jeu.",
    "The memory card in slot {1} could not be read. Check that it is pushed all the way in, or use the SD card for now.": "Impossible de lire la carte mémoire du port {1}. Vérifiez qu'elle est bien enfoncée, ou utilisez la carte SD pour l'instant.",
    'Wii U has no GameCube memory card slots.': "La Wii U n'a pas de ports pour cartes mémoire GameCube.",
})

T.update({
    "Reading the memory card": ("Leyendo la tarjeta de memoria", "メモリーカードを読み込み中", "Lendo o cartão de memória", "Lettura della scheda di memoria"),
    "Keep the card in its slot. Nothing is written to it.": ("Deja la tarjeta en su ranura. No se escribe nada en ella.", "カードをスロットに入れたままにしてください。何も書き込みません。", "Deixe o cartão no slot. Nada é gravado nele.", "Lascia la scheda nello slot. Non viene scritto nulla."),
})
KO.update({
    "Reading the memory card": "메모리 카드 읽는 중",
    "Keep the card in its slot. Nothing is written to it.": "카드를 슬롯에 그대로 두세요. 아무것도 쓰지 않습니다.",
})
FR.update({
    "Reading the memory card": "Lecture de la carte mémoire",
    "Keep the card in its slot. Nothing is written to it.": "Laissez la carte dans son port. Rien n'y est écrit.",
})

T['The real card could not be prepared. Check the card and try again.'] = ('No se pudo preparar la tarjeta real. Comprueba la tarjeta e inténtalo de nuevo.', '実物のカードを準備できませんでした。カードを確認してもう一度お試しください。', 'Não foi possível preparar o cartão real. Verifique o cartão e tente novamente.', 'Impossibile preparare la scheda reale. Controlla la scheda e riprova.')
KO['The real card could not be prepared. Check the card and try again.'] = '실제 카드를 준비하지 못했습니다. 카드를 확인하고 다시 시도하세요.'
FR['The real card could not be prepared. Check the card and try again.'] = 'Impossible de préparer la carte réelle. Vérifiez la carte et réessayez.'

# The theme browser (Settings > Theme > Get more themes).
T['Get more themes'] = ('Conseguir más temas', 'テーマを追加', 'Baixar mais temas', 'Scarica altri temi')
KO['Get more themes'] = '테마 더 받기'
FR['Get more themes'] = "Obtenir d'autres thèmes"

T['Browse'] = ('Explorar', '見る', 'Ver', 'Sfoglia')
KO['Browse'] = '둘러보기'
FR['Browse'] = 'Parcourir'


T['The theme in use was deleted, so the menu goes back to the default look. It restarts when you leave Settings.'] = ('Se borró el tema en uso, así que el menú vuelve al aspecto predeterminado. Se reinicia al salir de Ajustes.', '使っていたテーマを削除したので、メニューは標準の見た目に戻ります。設定を出ると再起動します。', 'O tema em uso foi apagado, então o menu volta ao visual padrão. Ele reinicia quando você sair das Configurações.', "Il tema in uso è stato eliminato, quindi il menu torna all'aspetto predefinito. Si riavvia quando esci dalle Impostazioni.")
KO['The theme in use was deleted, so the menu goes back to the default look. It restarts when you leave Settings.'] = '사용 중인 테마를 삭제해서 메뉴가 기본 모양으로 돌아갑니다. 설정을 나가면 다시 시작합니다.'
FR['The theme in use was deleted, so the menu goes back to the default look. It restarts when you leave Settings.'] = "Le thème utilisé a été supprimé, le menu revient donc à l'aspect par défaut. Il redémarre quand vous quittez les Réglages."

T['There is not enough free memory for the theme browser.'] = ('No hay memoria libre suficiente para el explorador de temas.', 'テーマ一覧を開くための空きメモリが足りません。', 'Não há memória livre suficiente para o navegador de temas.', "Non c'è abbastanza memoria libera per lo sfoglia-temi.")
KO['There is not enough free memory for the theme browser.'] = '테마 목록을 열 여유 메모리가 부족합니다.'
FR['There is not enough free memory for the theme browser.'] = "Il n'y a pas assez de mémoire libre pour le navigateur de thèmes."

T['Get'] = ('Obtener', '入手', 'Baixar', 'Scarica')
KO['Get'] = '받기'
FR['Get'] = 'Obtenir'

T['On the card'] = ('En la tarjeta', 'カードにあり', 'No cartão', 'Sulla scheda')
KO['On the card'] = '카드에 있음'
FR['On the card'] = 'Sur la carte'

T['Getting the list of themes...'] = ('Obteniendo la lista de temas...', 'テーマの一覧を取得しています...', 'Obtendo a lista de temas...', "Recupero dell'elenco dei temi...")
KO['Getting the list of themes...'] = '테마 목록을 가져오는 중...'
FR['Getting the list of themes...'] = 'Récupération de la liste des thèmes...'

T['Could not get the list'] = ('No se pudo obtener la lista', '一覧を取得できません', 'Não foi possível obter a lista', "Impossibile ottenere l'elenco")
KO['Could not get the list'] = '목록을 가져올 수 없음'
FR['Could not get the list'] = "Impossible d'obtenir la liste"

T['There are no themes in the list yet.'] = ('Todavía no hay temas en la lista.', '一覧にはまだテーマがありません。', 'Ainda não há temas na lista.', "Non ci sono ancora temi nell'elenco.")
KO['There are no themes in the list yet.'] = '목록에 아직 테마가 없습니다.'
FR['There are no themes in the list yet.'] = "Il n'y a pas encore de thème dans la liste."


T['A newer copy of {1} is out. Press A to update it, or delete it.'] = ('Hay una copia más nueva de {1}. Pulsa A para actualizarlo o borrarlo.', '{1}の新しい版があります。Aで更新または削除します。', 'Há uma cópia mais nova de {1}. Aperte A para atualizá-lo ou apagá-lo.', 'È disponibile una copia più recente di {1}. Premi A per aggiornarlo o eliminarlo.')
KO['A newer copy of {1} is out. Press A to update it, or delete it.'] = '{1}의 새 버전이 있습니다. A를 누르면 업데이트하거나 삭제합니다.'
FR['A newer copy of {1} is out. Press A to update it, or delete it.'] = 'Une copie plus récente de {1} est disponible. Appuyez sur A pour la mettre à jour ou le supprimer.'

T['A theme called {1} is already in sd:/riftwii/themes, and was not put there from here. Press A to replace it.'] = ('Ya hay un tema llamado {1} en sd:/riftwii/themes que no se puso desde aquí. Pulsa A para reemplazarlo.', '{1}というテーマがすでにsd:/riftwii/themesにあります(ここから入れたものではありません)。Aで置き換えます。', 'Já existe um tema chamado {1} em sd:/riftwii/themes, que não foi colocado por aqui. Aperte A para substituí-lo.', "C'è già un tema chiamato {1} in sd:/riftwii/themes, che non è stato messo da qui. Premi A per sostituirlo.")
KO['A theme called {1} is already in sd:/riftwii/themes, and was not put there from here. Press A to replace it.'] = '{1}이라는 테마가 이미 sd:/riftwii/themes에 있으며 여기서 넣은 것이 아닙니다. A를 누르면 교체합니다.'
FR['A theme called {1} is already in sd:/riftwii/themes, and was not put there from here. Press A to replace it.'] = "Un thème nommé {1} est déjà dans sd:/riftwii/themes et n'y a pas été mis d'ici. Appuyez sur A pour le remplacer."


T['{1} themes'] = ('{1} temas', '{1}件のテーマ', '{1} temas', '{1} temi')
KO['{1} themes'] = '테마 {1}개'
FR['{1} themes'] = '{1} thèmes'

T['by {1}'] = ('de {1}', '作者: {1}', 'por {1}', 'di {1}')
KO['by {1}'] = '제작: {1}'
FR['by {1}'] = 'par {1}'

T['License: {1}'] = ('Licencia: {1}', 'ライセンス: {1}', 'Licença: {1}', 'Licenza: {1}')
KO['License: {1}'] = '라이선스: {1}'
FR['License: {1}'] = 'Licence : {1}'

T['Size: {1}'] = ('Tamaño: {1}', 'サイズ: {1}', 'Tamanho: {1}', 'Dimensione: {1}')
KO['Size: {1}'] = '크기: {1}'
FR['Size: {1}'] = 'Taille : {1}'

T['Has its own music'] = ('Tiene su propia música', '専用のおんがくつき', 'Tem música própria', 'Ha una musica propria')
KO['Has its own music'] = '전용 음악 포함'
FR['Has its own music'] = 'A sa propre musique'

T['No preview'] = ('Sin vista previa', 'プレビューなし', 'Sem prévia', 'Nessuna anteprima')
KO['No preview'] = '미리보기 없음'
FR['No preview'] = "Pas d'aperçu"

T['Loading the preview...'] = ('Cargando la vista previa...', 'プレビューを読み込み中...', 'Carregando a prévia...', "Caricamento dell'anteprima...")
KO['Loading the preview...'] = '미리보기를 불러오는 중...'
FR['Loading the preview...'] = "Chargement de l'aperçu..."

T['Could not get the list of themes: {1}'] = ('No se pudo obtener la lista de temas: {1}', 'テーマの一覧を取得できません: {1}', 'Não foi possível obter a lista de temas: {1}', "Impossibile ottenere l'elenco dei temi: {1}")
KO['Could not get the list of themes: {1}'] = '테마 목록을 가져올 수 없습니다: {1}'
FR['Could not get the list of themes: {1}'] = "Impossible d'obtenir la liste des thèmes : {1}"

T['Delete {1}?'] = ('¿Borrar {1}?', '{1}を削除しますか?', 'Apagar {1}?', 'Eliminare {1}?')
KO['Delete {1}?'] = '{1}을(를) 삭제할까요?'
FR['Delete {1}?'] = 'Supprimer {1} ?'

T["The theme's folder is removed from sd:/riftwii/themes. You can download it again from here."] = ('La carpeta del tema se quita de sd:/riftwii/themes. Puedes volver a descargarlo desde aquí.', 'テーマのフォルダをsd:/riftwii/themesから削除します。ここからまたダウンロードできます。', 'A pasta do tema é removida de sd:/riftwii/themes. Você pode baixá-lo de novo por aqui.', 'La cartella del tema viene rimossa da sd:/riftwii/themes. Puoi scaricarlo di nuovo da qui.')
KO["The theme's folder is removed from sd:/riftwii/themes. You can download it again from here."] = '테마 폴더가 sd:/riftwii/themes에서 제거됩니다. 여기서 다시 받을 수 있습니다.'
FR["The theme's folder is removed from sd:/riftwii/themes. You can download it again from here."] = 'Le dossier du thème est retiré de sd:/riftwii/themes. Vous pouvez le télécharger de nouveau ici.'

T['A newer copy of this theme is out.'] = ('Hay una copia más nueva de este tema.', 'このテーマの新しい版があります。', 'Há uma cópia mais nova deste tema.', 'È disponibile una copia più recente di questo tema.')
KO['A newer copy of this theme is out.'] = '이 테마의 새 버전이 있습니다.'
FR['A newer copy of this theme is out.'] = 'Une copie plus récente de ce thème est disponible.'

T['Get the newer copy'] = ('Obtener la copia nueva', '新しい版を入手', 'Baixar a cópia nova', 'Scarica la copia nuova')
KO['Get the newer copy'] = '새 버전 받기'
FR['Get the newer copy'] = 'Obtenir la copie récente'

T['Remove the theme'] = ('Quitar el tema', 'テーマを削除', 'Remover o tema', 'Rimuovi il tema')
KO['Remove the theme'] = '테마 제거'
FR['Remove the theme'] = 'Retirer le thème'

T['Replace {1}?'] = ('¿Reemplazar {1}?', '{1}を置き換えますか?', 'Substituir {1}?', 'Sostituire {1}?')
KO['Replace {1}?'] = '{1}을(를) 교체할까요?'
FR['Replace {1}?'] = 'Remplacer {1} ?'

T['A theme called {1} is already in sd:/riftwii/themes, and it was not put there from here. The download replaces it.'] = ('Ya hay un tema llamado {1} en sd:/riftwii/themes y no se puso desde aquí. La descarga lo reemplaza.', '{1}というテーマがすでにsd:/riftwii/themesにあり、ここから入れたものではありません。ダウンロードすると置き換わります。', 'Já existe um tema chamado {1} em sd:/riftwii/themes, e ele não foi colocado por aqui. O download o substitui.', "C'è già un tema chiamato {1} in sd:/riftwii/themes e non è stato messo da qui. Il download lo sostituisce.")
KO['A theme called {1} is already in sd:/riftwii/themes, and it was not put there from here. The download replaces it.'] = '{1}이라는 테마가 이미 sd:/riftwii/themes에 있으며 여기서 넣은 것이 아닙니다. 받으면 교체됩니다.'
FR['A theme called {1} is already in sd:/riftwii/themes, and it was not put there from here. The download replaces it.'] = "Un thème nommé {1} est déjà dans sd:/riftwii/themes et n'y a pas été mis d'ici. Le téléchargement le remplace."

T['Replace'] = ('Reemplazar', '置き換える', 'Substituir', 'Sostituisci')
KO['Replace'] = '교체'
FR['Replace'] = 'Remplacer'

T['{1} is deleted. It was the theme in use, so the menu goes back to the default look.'] = ('Se borró {1}. Era el tema en uso, así que el menú vuelve al aspecto predeterminado.', '{1}を削除しました。使用中のテーマだったので、メニューは標準の見た目に戻ります。', '{1} foi apagado. Era o tema em uso, então o menu volta ao visual padrão.', "{1} è stato eliminato. Era il tema in uso, quindi il menu torna all'aspetto predefinito.")
KO['{1} is deleted. It was the theme in use, so the menu goes back to the default look.'] = '{1}을(를) 삭제했습니다. 사용 중인 테마였으므로 메뉴가 기본 모양으로 돌아갑니다.'
FR['{1} is deleted. It was the theme in use, so the menu goes back to the default look.'] = "{1} est supprimé. C'était le thème utilisé, le menu revient donc à l'aspect par défaut."

T['{1} is deleted.'] = ('Se borró {1}.', '{1}を削除しました。', '{1} foi apagado.', '{1} è stato eliminato.')
KO['{1} is deleted.'] = '{1}을(를) 삭제했습니다.'
FR['{1} is deleted.'] = '{1} est supprimé.'

T['Theme not deleted'] = ('Tema no borrado', 'テーマを削除できません', 'Tema não apagado', 'Tema non eliminato')
KO['Theme not deleted'] = '테마를 삭제하지 못함'
FR['Theme not deleted'] = 'Thème non supprimé'

T['{1} could not be deleted: {2}'] = ('No se pudo borrar {1}: {2}', '{1}を削除できませんでした: {2}', 'Não foi possível apagar {1}: {2}', 'Impossibile eliminare {1}: {2}')
KO['{1} could not be deleted: {2}'] = '{1}을(를) 삭제할 수 없습니다: {2}'
FR['{1} could not be deleted: {2}'] = 'Impossible de supprimer {1} : {2}'


T['Stopped. Nothing was changed.'] = ('Detenido. No se cambió nada.', '中止しました。何も変更されていません。', 'Interrompido. Nada foi alterado.', 'Interrotto. Non è cambiato nulla.')
KO['Stopped. Nothing was changed.'] = '중지했습니다. 아무것도 바뀌지 않았습니다.'
FR['Stopped. Nothing was changed.'] = "Arrêté. Rien n'a été modifié."

T['Theme not installed'] = ('Tema no instalado', 'テーマをインストールできません', 'Tema não instalado', 'Tema non installato')
KO['Theme not installed'] = '테마를 설치하지 못함'
FR['Theme not installed'] = 'Thème non installé'

T['{1} could not be installed: {2}. Nothing was changed.'] = ('No se pudo instalar {1}: {2}. No se cambió nada.', '{1}をインストールできませんでした: {2}。何も変更されていません。', 'Não foi possível instalar {1}: {2}. Nada foi alterado.', 'Impossibile installare {1}: {2}. Non è cambiato nulla.')
KO['{1} could not be installed: {2}. Nothing was changed.'] = '{1}을(를) 설치할 수 없습니다: {2}. 아무것도 바뀌지 않았습니다.'
FR['{1} could not be installed: {2}. Nothing was changed.'] = "Impossible d'installer {1} : {2}. Rien n'a été modifié."

T['{1} was not installed.'] = ('No se instaló {1}.', '{1}はインストールされませんでした。', '{1} não foi instalado.', '{1} non è stato installato.')
KO['{1} was not installed.'] = '{1}은(는) 설치되지 않았습니다.'
FR['{1} was not installed.'] = "{1} n'a pas été installé."

T['Downloading a theme'] = ('Descargando un tema', 'テーマをダウンロード中', 'Baixando um tema', 'Download di un tema')
KO['Downloading a theme'] = '테마 다운로드 중'
FR['Downloading a theme'] = "Téléchargement d'un thème"

T['Stopping...'] = ('Deteniendo...', '中止しています...', 'Parando...', 'Interruzione...')
KO['Stopping...'] = '중지하는 중...'
FR['Stopping...'] = 'Arrêt...'

T['The theme browser is busy. Try again in a moment.'] = ('El explorador de temas está ocupado. Inténtalo de nuevo en un momento.', 'テーマ一覧は処理中です。少ししてからもう一度お試しください。', 'O navegador de temas está ocupado. Tente de novo em instantes.', 'Lo sfoglia-temi è occupato. Riprova tra un momento.')
KO['The theme browser is busy. Try again in a moment.'] = '테마 목록이 사용 중입니다. 잠시 후 다시 시도하세요.'
FR['The theme browser is busy. Try again in a moment.'] = 'Le navigateur de thèmes est occupé. Réessayez dans un instant.'

T['{1}: {2} of {3} downloaded'] = ('{1}: {2} de {3} descargados', '{1}: {3}のうち{2}をダウンロード済み', '{1}: {2} de {3} baixados', '{1}: {2} di {3} scaricati')
KO['{1}: {2} of {3} downloaded'] = '{1}: {3} 중 {2} 받음'
FR['{1}: {2} of {3} downloaded'] = '{1} : {2} sur {3} téléchargés'

T['{1}: checking the download...'] = ('{1}: comprobando la descarga...', '{1}: ダウンロードを確認しています...', '{1}: verificando o download...', '{1}: controllo del download...')
KO['{1}: checking the download...'] = '{1}: 다운로드를 확인하는 중...'
FR['{1}: checking the download...'] = '{1} : vérification du téléchargement...'

T['{1}: unpacking, file {2} of {3}'] = ('{1}: descomprimiendo, archivo {2} de {3}', '{1}: 展開中、{3}個中{2}個目のファイル', '{1}: descompactando, arquivo {2} de {3}', '{1}: estrazione, file {2} di {3}')
KO['{1}: unpacking, file {2} of {3}'] = '{1}: 압축 푸는 중, 파일 {3}개 중 {2}번째'
FR['{1}: unpacking, file {2} of {3}'] = '{1} : décompression, fichier {2} sur {3}'

T['{1}: checking the theme...'] = ('{1}: comprobando el tema...', '{1}: テーマを確認しています...', '{1}: verificando o tema...', '{1}: controllo del tema...')
KO['{1}: checking the theme...'] = '{1}: 테마를 확인하는 중...'
FR['{1}: checking the theme...'] = '{1} : vérification du thème...'

T['{1}: putting it in place...'] = ('{1}: colocándolo en su sitio...', '{1}: 所定の場所に置いています...', '{1}: colocando no lugar...', '{1}: sistemazione al suo posto...')
KO['{1}: putting it in place...'] = '{1}: 제자리에 놓는 중...'
FR['{1}: putting it in place...'] = '{1} : mise en place...'

T['1 theme'] = ('1 tema', '1件のテーマ', '1 tema', '1 tema')
KO['1 theme'] = '테마 1개'
FR['1 theme'] = '1 thème'

# System Menu audio, read live from the console.
T['Wii Menu sounds'] = ('Sonidos del Menú de Wii', 'Wiiメニューの音', 'Sons do Wii Menu', 'Suoni del menu Wii')
KO['Wii Menu sounds'] = 'Wii 메뉴 소리'
FR['Wii Menu sounds'] = 'Sons du menu Wii'

T['Wii Menu music'] = ('Música del Menú de Wii', 'Wiiメニューの音楽', 'Música do Wii Menu', 'Musica del menu Wii')
KO['Wii Menu music'] = 'Wii 메뉴 음악'
FR['Wii Menu music'] = 'Musique du menu Wii'



T['The SD card was taken out.'] = ('La tarjeta SD fue retirada.', 'SDカードがはずれました。', 'O cartão SD foi removido.', 'La scheda SD è stata rimossa.')
KO['The SD card was taken out.'] = 'SD 카드가 제거되었습니다.'
FR['The SD card was taken out.'] = 'La carte SD a été retirée.'
T['Put the SD card back in first.'] = ('Primero vuelve a insertar la tarjeta SD.', 'さきにSDカードを入れてください。', 'Primeiro coloque o cartão SD de volta.', 'Prima reinserisci la scheda SD.')
KO['Put the SD card back in first.'] = '먼저 SD 카드를 다시 넣어 주세요.'
FR['Put the SD card back in first.'] = 'Remettez d’abord la carte SD.'

T['The SD card is back in. Reading it again.'] = ('La tarjeta SD está de vuelta. Leyéndola de nuevo.', 'SDカードがもどりました。よみなおしています。', 'O cartão SD está de volta. Lendo novamente.', 'La scheda SD è di nuovo inserita. Lettura in corso.')
KO['The SD card is back in. Reading it again.'] = 'SD 카드가 다시 삽입되었습니다. 다시 읽는 중입니다.'
FR['The SD card is back in. Reading it again.'] = 'La carte SD est de retour. Nouvelle lecture en cours.'

# For developers with a USB Gecko (Settings > Help: wii/core/gecko.hpp, vendor-gecko).
T.update({
    "USB Gecko log": ("Registro por USB Gecko", "USB Geckoへのログ", "Registro no USB Gecko", "Registro su USB Gecko"),
    "WiiRD debugger": ("Depurador WiiRD", "WiiRDデバッガー", "Depurador WiiRD", "Debugger WiiRD"),
    "Pause at start": ("Pausa al empezar", "開始時に止める", "Pausar no início", "Pausa all'avvio"),
    "Off from the next start of RiftWii.": (
        "Desactivado desde el próximo inicio de RiftWii.",
        "次にRiftWiiを起動したときからオフになります。",
        "Desligado a partir da próxima vez que o RiftWii abrir.",
        "Disattivato dal prossimo avvio di RiftWii."),
    "On, but nothing on the PC reads the USB Gecko in slot B, so the log stopped. Start the reader on the PC, then turn this off and on again.": (
        "Activado, pero nada en el PC lee el USB Gecko de la ranura B, así que el registro se ha detenido. Abre el lector en el PC y luego desactiva y activa esto otra vez.",
        "オンですが、PCでスロットBのUSB Geckoを読むものがないため、ログは止まりました。PCで読み取りを始めてから、これをオフにして、もう一度オンにしてください。",
        "Ligado, mas nada no PC lê o USB Gecko do slot B, então o registro parou. Abra o leitor no PC e depois desligue e ligue isto de novo.",
        "Attivo, ma nulla sul PC legge l'USB Gecko nello slot B, quindi il registro si è fermato. Avvia il lettore sul PC, poi disattiva e riattiva questa opzione."),
    "On. RiftWii's log now also goes to the USB Gecko in slot B.": (
        "Activado. El registro de RiftWii ahora también va al USB Gecko de la ranura B.",
        "オンです。RiftWiiのログはスロットBのUSB Geckoにも送られます。",
        "Ligado. O registro do RiftWii agora também vai para o USB Gecko no slot B.",
        "Attivato. Il registro di RiftWii ora va anche all'USB Gecko nello slot B."),
    "On from the next start of RiftWii. No USB Gecko answers in slot B now.": (
        "Activado desde el próximo inicio de RiftWii. Ahora ningún USB Gecko responde en la ranura B.",
        "次にRiftWiiを起動したときからオンになります。今はスロットBのUSB Geckoが応答しません。",
        "Ligado a partir da próxima vez que o RiftWii abrir. Nenhum USB Gecko responde no slot B agora.",
        "Attivato dal prossimo avvio di RiftWii. Ora nessun USB Gecko risponde nello slot B."),
    "Games start with the plain code handler.": (
        "Los juegos empiezan con el gestor de códigos normal.",
        "ゲームは通常のコードハンドラーで起動します。",
        "Os jogos começam com o gerenciador de códigos normal.",
        "I giochi partono con il gestore dei codici normale."),
    "Wii games start with the WiiRD debugger, except ones whose RiftWii hooks need its memory. Connect from the PC once the game is running.": (
        "Los juegos de Wii empiezan con el depurador WiiRD, salvo aquellos cuyos ganchos de RiftWii necesitan su memoria. Conéctate desde el PC cuando el juego esté en marcha.",
        "WiiのゲームはWiiRDデバッガー付きで起動します。ただし、RiftWiiのフックがそのメモリを使うゲームはデバッガーなしで起動します。ゲームが始まったらPCから接続してください。",
        "Os jogos de Wii começam com o depurador WiiRD, exceto aqueles cujos ganchos do RiftWii precisam da memória dele. Conecte pelo PC quando o jogo estiver rodando.",
        "I giochi Wii partono con il debugger WiiRD, tranne quelli i cui agganci di RiftWii usano la sua memoria. Collegati dal PC quando il gioco è avviato."),
    "No USB Gecko answers in slot B or A now. Without one, games start without the debugger.": (
        "Ahora ningún USB Gecko responde en la ranura B ni en la A. Sin uno, los juegos empiezan sin el depurador.",
        "今はスロットBにもAにもUSB Geckoが応答しません。USB Geckoがないと、ゲームはデバッガーなしで起動します。",
        "Nenhum USB Gecko responde no slot B nem no A agora. Sem um, os jogos começam sem o depurador.",
        "Ora nessun USB Gecko risponde nello slot B né nello A. Senza, i giochi partono senza debugger."),
})
KO.update({
    "USB Gecko log": "USB Gecko 로그",
    "WiiRD debugger": "WiiRD 디버거",
    "Pause at start": "시작할 때 일시 정지",
    "Off from the next start of RiftWii.": "다음에 RiftWii를 실행할 때부터 꺼집니다.",
    "On, but nothing on the PC reads the USB Gecko in slot B, so the log stopped. Start the reader on the PC, then turn this off and on again.": "켜져 있지만 PC에서 슬롯 B의 USB Gecko를 읽는 것이 없어 로그가 멈췄습니다. PC에서 읽기를 시작한 뒤 이 설정을 껐다가 다시 켜세요.",
    "On. RiftWii's log now also goes to the USB Gecko in slot B.": "켜졌습니다. 이제 RiftWii의 로그가 슬롯 B의 USB Gecko로도 보내집니다.",
    "On from the next start of RiftWii. No USB Gecko answers in slot B now.": "다음에 RiftWii를 실행할 때부터 켜집니다. 지금은 슬롯 B의 USB Gecko가 응답하지 않습니다.",
    "Games start with the plain code handler.": "게임이 일반 코드 핸들러로 시작됩니다.",
    "Wii games start with the WiiRD debugger, except ones whose RiftWii hooks need its memory. Connect from the PC once the game is running.": "Wii 게임이 WiiRD 디버거와 함께 시작됩니다. 단, RiftWii의 후크가 그 메모리를 쓰는 게임은 디버거 없이 시작됩니다. 게임이 실행되면 PC에서 연결하세요.",
    "No USB Gecko answers in slot B or A now. Without one, games start without the debugger.": "지금은 슬롯 B와 A 모두 USB Gecko가 응답하지 않습니다. 없으면 게임이 디버거 없이 시작됩니다.",
})
FR.update({
    "USB Gecko log": "Journal sur USB Gecko",
    "WiiRD debugger": "Débogueur WiiRD",
    "Pause at start": "Pause au démarrage",
    "Off from the next start of RiftWii.": "Désactivé au prochain démarrage de RiftWii.",
    "On, but nothing on the PC reads the USB Gecko in slot B, so the log stopped. Start the reader on the PC, then turn this off and on again.": "Activé, mais rien sur le PC ne lit l'USB Gecko du port B, donc le journal s'est arrêté. Lancez la lecture sur le PC, puis désactivez et réactivez ce réglage.",
    "On. RiftWii's log now also goes to the USB Gecko in slot B.": "Activé. Le journal de RiftWii part maintenant aussi vers l'USB Gecko du port B.",
    "On from the next start of RiftWii. No USB Gecko answers in slot B now.": "Activé au prochain démarrage de RiftWii. Aucun USB Gecko ne répond dans le port B pour l'instant.",
    "Games start with the plain code handler.": "Les jeux démarrent avec le gestionnaire de codes normal.",
    "Wii games start with the WiiRD debugger, except ones whose RiftWii hooks need its memory. Connect from the PC once the game is running.": "Les jeux Wii démarrent avec le débogueur WiiRD, sauf ceux dont les crochets de RiftWii ont besoin de sa mémoire. Connectez-vous depuis le PC une fois le jeu lancé.",
    "No USB Gecko answers in slot B or A now. Without one, games start without the debugger.": "Aucun USB Gecko ne répond dans le port B ni dans le port A pour l'instant. Sans lui, les jeux démarrent sans le débogueur.",
})
T['A search looks through every genre. Press 1 to end it first.'] = ('Una búsqueda mira en todos los géneros. Pulsa 1 para terminarla primero.', '検索はすべてのジャンルから探します。先に1を押して検索を終えてください。', 'Uma busca procura em todos os gêneros. Aperte 1 para encerrá-la primeiro.', 'Una ricerca guarda in tutti i generi. Premi 1 per terminarla prima.')
KO['A search looks through every genre. Press 1 to end it first.'] = '검색은 모든 장르에서 찾습니다. 먼저 1을 눌러 검색을 끝내 주세요.'
FR['A search looks through every genre. Press 1 to end it first.'] = 'Une recherche parcourt tous les genres. Appuyez d’abord sur 1 pour la terminer.'

T['Homebrew apps have no genres.'] = ('Las apps homebrew no tienen géneros.', 'ホームブリューのアプリにはジャンルがありません。', 'Os apps homebrew não têm gêneros.', 'Le app homebrew non hanno generi.')
KO['Homebrew apps have no genres.'] = '홈브루 앱에는 장르가 없습니다.'
FR['Homebrew apps have no genres.'] = 'Les applications homebrew n’ont pas de genre.'

T['No genres yet.'] = ('Aún no hay géneros.', 'まだジャンルがありません。', 'Ainda não há gêneros.', 'Ancora nessun genere.')
KO['No genres yet.'] = '아직 장르가 없습니다.'
FR['No genres yet.'] = 'Pas encore de genres.'

T['Every genre'] = ('Todos los géneros', 'すべてのジャンル', 'Todos os gêneros', 'Tutti i generi')
KO['Every genre'] = '모든 장르'
FR['Every genre'] = 'Tous les genres'

T['Up/Down: genre   Let go: show'] = ('Arriba/Abajo: género   Suelta: mostrar', '上下: ジャンル   はなす: 表示', 'Cima/Baixo: gênero   Solte: mostrar', 'Su/Giù: genere   Rilascia: mostra')
KO['Up/Down: genre   Let go: show'] = '위/아래: 장르   떼기: 보기'
FR['Up/Down: genre   Let go: show'] = 'Haut/Bas : genre   Relâcher : afficher'

MORE = {"ko": KO, "fr": FR}
NAMES["ko"] = "Korean"
NAMES["fr"] = "French"


# Korean's separate font may be missing; the fallback catalog is English.
T.update({
    "The menu is in English: copy apps/riftwii/korean.ttf from the RiftWii zip to the SD card and select RiftWii's menu font, or use the Wii Menu font on a Korean Wii.": (
        "El menú está en inglés: copia apps/riftwii/korean.ttf del zip de RiftWii a la tarjeta SD y elige la fuente de RiftWii, o usa la fuente del Menú de Wii en una Wii coreana.",
        "メニューは英語です。RiftWiiのzipにあるapps/riftwii/korean.ttfをSDカードにコピーしてRiftWiiのフォントを選んでください。または韓国版WiiでWiiメニューのフォントを使ってください。",
        "O menu está em inglês: copie apps/riftwii/korean.ttf do zip do RiftWii para o cartão SD e escolha a fonte do RiftWii, ou use a fonte do Wii Menu em um Wii coreano.",
        "Il menu è in inglese: copia apps/riftwii/korean.ttf dallo zip di RiftWii sulla scheda SD e scegli il carattere di RiftWii, oppure usa il carattere del Menu Wii su una Wii coreana."),
})
KO.update({
    "The menu is in English: copy apps/riftwii/korean.ttf from the RiftWii zip to the SD card and select RiftWii's menu font, or use the Wii Menu font on a Korean Wii.": "메뉴가 영어로 표시됩니다. RiftWii zip의 apps/riftwii/korean.ttf를 SD 카드에 복사하고 RiftWii 메뉴 글꼴을 선택하거나, 한국 Wii에서 Wii 메뉴 글꼴을 사용하세요.",
})
FR.update({
    "The menu is in English: copy apps/riftwii/korean.ttf from the RiftWii zip to the SD card and select RiftWii's menu font, or use the Wii Menu font on a Korean Wii.": "Le menu est en anglais : copiez apps/riftwii/korean.ttf du zip de RiftWii sur la carte SD et choisissez la police de RiftWii, ou utilisez celle du Menu Wii sur une Wii coréenne.",
})


# Settings > Copy a game disc (wii/storage/disccopy.hpp).
T.update({
    "Copy a game disc": ("Copiar un disco de juego", "ゲームディスクをコピー", "Copiar um disco de jogo", "Copia un disco di gioco"),
    "Reading a whole disc needs a d2x cIOS, and this Wii has none. Install d2x (wii.hacks.guide/cios), then try again.": (
        "Leer un disco entero necesita un cIOS d2x, y esta Wii no tiene ninguno. Instala d2x (wii.hacks.guide/cios) e inténtalo de nuevo.",
        "ディスク全体を読むにはd2x cIOSが必要ですが、このWiiにはありません。d2x (wii.hacks.guide/cios) をインストールしてから、もう一度お試しください。",
        "Ler um disco inteiro precisa de um cIOS d2x, e este Wii não tem nenhum. Instale o d2x (wii.hacks.guide/cios) e tente de novo.",
        "Leggere un disco intero richiede un cIOS d2x, e questa Wii non ne ha. Installa d2x (wii.hacks.guide/cios) e riprova."),
    "The Wii's own IOS reads only the start of a disc. RiftWii restarts under IOS{1} (d2x) for this session; then choose Copy a game disc again.": (
        "El IOS de la propia Wii solo lee el principio de un disco. RiftWii se reinicia con IOS{1} (d2x) para esta sesión; luego elige otra vez Copiar un disco de juego.",
        "Wii本体のIOSはディスクの最初しか読めません。RiftWiiはこのセッションの間IOS{1} (d2x) で再起動します。そのあと、もう一度「ゲームディスクをコピー」を選んでください。",
        "O IOS do próprio Wii lê só o começo de um disco. O RiftWii reinicia com o IOS{1} (d2x) nesta sessão; depois escolha Copiar um disco de jogo de novo.",
        "L'IOS della Wii legge solo l'inizio di un disco. RiftWii si riavvia con IOS{1} (d2x) per questa sessione; poi scegli di nuovo Copia un disco di gioco."),
    "The menu runs under IOS{1} for this session, to copy a game disc. Settings > Drives > Copy a game disc.": (
        "El menú usa IOS{1} en esta sesión, para copiar un disco de juego. Ajustes > Unidades > Copiar un disco de juego.",
        "このセッションの間、ゲームディスクをコピーするためにメニューはIOS{1}で動きます。設定 > ドライブ > ゲームディスクをコピー。",
        "O menu usa o IOS{1} nesta sessão, para copiar um disco de jogo. Configurações > Unidades > Copiar um disco de jogo.",
        "In questa sessione il menu usa IOS{1}, per copiare un disco di gioco. Impostazioni > Unità > Copia un disco di gioco."),
    "There is no SD card or FAT32 USB drive to copy the disc to.": (
        "No hay una tarjeta SD ni una unidad USB FAT32 a la que copiar el disco.",
        "ディスクをコピーできるSDカードもFAT32のUSBドライブもありません。",
        "Não há cartão SD nem unidade USB FAT32 para onde copiar o disco.",
        "Non c'è una scheda SD né un'unità USB FAT32 su cui copiare il disco."),
    "The disc can't be copied: {1}": (
        "No se puede copiar el disco: {1}",
        "ディスクをコピーできません: {1}",
        "O disco não pode ser copiado: {1}",
        "Il disco non si può copiare: {1}"),
    "Where should {1} go? It needs {2}.": (
        "¿Dónde copiar {1}? Necesita {2}.",
        "{1}をどこにコピーしますか？{2}必要です。",
        "Para onde copiar {1}? Precisa de {2}.",
        "Dove copiare {1}? Servono {2}."),
    "{1} free": ("{1} libres", "空き {1}", "{1} livres", "{1} liberi"),
    "{1} needs {2}, and the {3} has {4} free.": (
        "{1} necesita {2}, y en {3} quedan {4} libres.",
        "{1}には{2}必要ですが、{3}の空きは{4}です。",
        "{1} precisa de {2}, e em {3} há {4} livres.",
        "{1} richiede {2}, e su {3} ci sono {4} liberi."),
    "Copy {1} ({2}) to {3}? Every partition of the disc goes in: the game, the system update and any channel. This takes about {4} minutes.": (
        "¿Copiar {1} ({2}) a {3}? Se copian todas las particiones del disco: el juego, la actualización del sistema y cualquier canal. Tarda unos {4} minutos.",
        "{1} ({2}) を{3}にコピーしますか？ゲーム、本体更新、チャンネルなど、ディスクのすべてのパーティションを入れます。約{4}分かかります。",
        "Copiar {1} ({2}) para {3}? Todas as partições do disco vão junto: o jogo, a atualização do sistema e qualquer canal. Leva cerca de {4} minutos.",
        "Copiare {1} ({2}) in {3}? Vanno copiate tutte le partizioni del disco: il gioco, l'aggiornamento di sistema e ogni canale. Ci vogliono circa {4} minuti."),
    "{1} partition(s) could not be looked into, so they are copied whole.": (
        "No se pudo mirar dentro de {1} partición(es), así que se copian enteras.",
        "{1}個のパーティションは中身を読めないため、まるごとコピーします。",
        "Não foi possível olhar dentro de {1} partição(ões), então elas são copiadas inteiras.",
        "Non è stato possibile guardare dentro {1} partizione/i, quindi vengono copiate per intero."),
    "Copying {1}": ("Copiando {1}", "{1}をコピー中", "Copiando {1}", "Copia di {1}"),
    "From the disc to the {1}": ("Del disco a: {1}", "ディスクから{1}へ", "Do disco para: {1}", "Dal disco a: {1}"),
    "Stop copying {1}?": ("¿Dejar de copiar {1}?", "{1}のコピーを中止しますか？", "Parar de copiar {1}?", "Interrompere la copia di {1}?"),
    "What is copied so far is deleted. It can be copied again later, from the start.": (
        "Lo copiado hasta ahora se borra. Se puede volver a copiar más tarde, desde el principio.",
        "ここまでコピーした分は削除されます。あとで最初からコピーし直せます。",
        "O que foi copiado até agora é apagado. Dá para copiar de novo depois, do começo.",
        "Quanto copiato finora viene cancellato. Si può copiare di nuovo più tardi, dall'inizio."),
    "{1} is already on the {2}: {3}": (
        "{1} ya está en {2}: {3}",
        "{1}はすでに{2}にあります: {3}",
        "{1} já está em {2}: {3}",
        "{1} è già su {2}: {3}"),
    "{1} could not be copied: {2}. Nothing was kept.": (
        "No se pudo copiar {1}: {2}. No se ha guardado nada.",
        "{1}をコピーできませんでした: {2}。何も残していません。",
        "Não foi possível copiar {1}: {2}. Nada foi mantido.",
        "Impossibile copiare {1}: {2}. Non è stato tenuto nulla."),
    "{1} is copied to the {2}. It is on Home now, and plays without the disc.": (
        "{1} se ha copiado en {2}. Ya está en Inicio y se juega sin el disco.",
        "{1}を{2}にコピーしました。ホームに表示され、ディスクなしで遊べます。",
        "{1} foi copiado para {2}. Já está no Início e funciona sem o disco.",
        "{1} è stato copiato su {2}. Ora è nella Home e si gioca senza il disco."),
    "Copying a disc needs a real Wii: Dolphin can't read a whole disc.": (
        "Copiar un disco necesita una Wii de verdad: Dolphin no puede leer un disco entero.",
        "ディスクのコピーには本物のWiiが必要です。Dolphinはディスク全体を読めません。",
        "Copiar um disco precisa de um Wii de verdade: o Dolphin não consegue ler um disco inteiro.",
        "Per copiare un disco serve una Wii vera: Dolphin non può leggere un disco intero."),
    "The menu runs under IOS{1}, which is not d2x, so it can't read a whole disc. Choose IOS 58 or a d2x cIOS in Settings > Menu > Menu IOS, start RiftWii again, then choose Copy a game disc.": (
        "El menú funciona con IOS{1}, que no es d2x, así que no puede leer un disco entero. Elige IOS 58 o un cIOS d2x en Ajustes > Menú > IOS del menú, vuelve a iniciar RiftWii y luego elige Copiar un disco de juego.",
        "メニューはd2xではないIOS{1}で動いているため、ディスク全体を読めません。設定 > メニュー > メニューのIOSでIOS 58かd2xのcIOSを選び、RiftWiiを起動し直してから、ゲームディスクをコピーを選んでください。",
        "O menu roda no IOS{1}, que não é d2x, então não consegue ler um disco inteiro. Escolha o IOS 58 ou um cIOS d2x em Configurações > Menu > IOS do menu, inicie o RiftWii de novo e depois escolha Copiar um disco de jogo.",
        "Il menu usa l'IOS{1}, che non è d2x, quindi non può leggere un disco intero. Scegli l'IOS 58 o un cIOS d2x in Impostazioni > Menu > IOS del menu, riavvia RiftWii e poi scegli Copia un disco di gioco."),
    "Settings > Menu > Menu IOS is set to IOS{1}, which takes effect the next time RiftWii starts. Start RiftWii again, then choose Copy a game disc.": (
        "Ajustes > Menú > IOS del menú está en IOS{1}, que se aplica la próxima vez que se abra RiftWii. Vuelve a iniciar RiftWii y luego elige Copiar un disco de juego.",
        "設定 > メニュー > メニューのIOSはIOS{1}ですが、RiftWiiを次に起動したときから使われます。RiftWiiを起動し直してから、ゲームディスクをコピーを選んでください。",
        "Configurações > Menu > IOS do menu está no IOS{1}, que vale a partir da próxima vez que o RiftWii abrir. Inicie o RiftWii de novo e depois escolha Copiar um disco de jogo.",
        "Impostazioni > Menu > IOS del menu è impostato sull'IOS{1}, che si applica al prossimo avvio di RiftWii. Riavvia RiftWii e poi scegli Copia un disco di gioco."),
    "The USB drive is not FAT32 (NTFS, for example), and a copy can only go to a FAT32 USB drive or the SD card.": (
        "La unidad USB no es FAT32 (es NTFS, por ejemplo), y una copia solo puede ir a una unidad USB FAT32 o a la tarjeta SD.",
        "USBドライブがFAT32ではありません(NTFSなど)。コピーできるのはFAT32のUSBドライブかSDカードだけです。",
        "A unidade USB não é FAT32 (é NTFS, por exemplo), e uma cópia só pode ir para uma unidade USB FAT32 ou para o cartão SD.",
        "L'unità USB non è FAT32 (è NTFS, per esempio), e una copia può andare solo su un'unità USB FAT32 o sulla scheda SD."),
    "The USB drive is not FAT32, so the copy goes to the SD card.": (
        "La unidad USB no es FAT32, así que la copia va a la tarjeta SD.",
        "USBドライブがFAT32ではないため、SDカードにコピーします。",
        "A unidade USB não é FAT32, então a cópia vai para o cartão SD.",
        "L'unità USB non è FAT32, quindi la copia va sulla scheda SD."),
    "{1} is copied to the {2}, and plays without the disc. It is on Home once Settings > Drives > Games on the SD card is set to Look for them.": (
        "{1} se ha copiado en {2} y se juega sin el disco. Aparecerá en Inicio cuando Ajustes > Unidades > Juegos en la tarjeta SD esté en Buscarlos.",
        "{1}を{2}にコピーしました。ディスクなしで遊べます。設定 > ドライブ > SDカードのゲームを「探す」にすると、ホームに表示されます。",
        "{1} foi copiado para {2} e funciona sem o disco. Ele aparece no Início quando Configurações > Unidades > Jogos no cartão SD estiver em Procurar.",
        "{1} è stato copiato su {2} e si gioca senza il disco. Compare nella Home quando Impostazioni > Unità > Giochi sulla scheda SD è su Cercali."),
    "{1} is copied to the {2}, and plays without the disc. It is on Home once Settings > Home > Games from is set to All games.": (
        "{1} se ha copiado en {2} y se juega sin el disco. Aparecerá en Inicio cuando Ajustes > Inicio > Juegos de esté en Todos los juegos.",
        "{1}を{2}にコピーしました。ディスクなしで遊べます。設定 > ホーム > ゲームの場所を「すべてのゲーム」にすると、ホームに表示されます。",
        "{1} foi copiado para {2} e funciona sem o disco. Ele aparece no Início quando Configurações > Início > Jogos de estiver em Todos os jogos.",
        "{1} è stato copiato su {2} e si gioca senza il disco. Compare nella Home quando Impostazioni > Home > Giochi da è su Tutti i giochi."),
    "{1} is copied to the {2}, and plays without the disc. Parental controls hide it on Home: its age rating is above the highest age allowed.": (
        "{1} se ha copiado en {2} y se juega sin el disco. El control parental lo oculta en Inicio: su clasificación por edad supera la edad máxima permitida.",
        "{1}を{2}にコピーしました。ディスクなしで遊べます。ペアレンタルコントロールにより、ホームには表示されません。対象年れいが、選んだ年れいより上です。",
        "{1} foi copiado para {2} e funciona sem o disco. O controle dos pais o oculta no Início: a classificação etária dele está acima da idade máxima permitida.",
        "{1} è stato copiato su {2} e si gioca senza il disco. Il controllo genitori lo nasconde nella Home: la sua classificazione per età supera l'età massima consentita."),
    "{1} is copied to the {2}, and plays without the disc. To see it on Home, choose Show > All games.": (
        "{1} se ha copiado en {2} y se juega sin el disco. Para verlo en Inicio, elige Ver > Todos los juegos.",
        "{1}を{2}にコピーしました。ディスクなしで遊べます。ホームで見るには、表示 > すべてのゲームを選んでください。",
        "{1} foi copiado para {2} e funciona sem o disco. Para vê-lo no Início, escolha Ver > Todos os jogos.",
        "{1} è stato copiato su {2} e si gioca senza il disco. Per vederlo nella Home, scegli Mostra > Tutti i giochi."),
})
MORE["ko"].update({
    "Copy a game disc": "게임 디스크 복사",
    "Reading a whole disc needs a d2x cIOS, and this Wii has none. Install d2x (wii.hacks.guide/cios), then try again.": "디스크 전체를 읽으려면 d2x cIOS가 필요한데, 이 Wii에는 없습니다. d2x(wii.hacks.guide/cios)를 설치한 뒤 다시 시도하세요.",
    "The Wii's own IOS reads only the start of a disc. RiftWii restarts under IOS{1} (d2x) for this session; then choose Copy a game disc again.": "Wii 본체의 IOS는 디스크의 처음 부분만 읽습니다. RiftWii가 이번 세션 동안 IOS{1}(d2x)로 다시 시작합니다. 그다음 게임 디스크 복사를 다시 선택하세요.",
    "The menu runs under IOS{1} for this session, to copy a game disc. Settings > Drives > Copy a game disc.": "게임 디스크를 복사하기 위해 이번 세션 동안 메뉴가 IOS{1}에서 실행됩니다. 설정 > 드라이브 > 게임 디스크 복사.",
    "There is no SD card or FAT32 USB drive to copy the disc to.": "디스크를 복사할 SD 카드나 FAT32 USB 드라이브가 없습니다.",
    "The disc can't be copied: {1}": "디스크를 복사할 수 없습니다: {1}",
    "Where should {1} go? It needs {2}.": "{1}을(를) 어디에 복사할까요? {2}이(가) 필요합니다.",
    "{1} free": "{1} 남음",
    "{1} needs {2}, and the {3} has {4} free.": "{1}에는 {2}이(가) 필요한데, {3}에 남은 공간은 {4}입니다.",
    "Copy {1} ({2}) to {3}? Every partition of the disc goes in: the game, the system update and any channel. This takes about {4} minutes.": "{1}({2})을(를) {3}에 복사할까요? 게임, 시스템 업데이트, 채널 등 디스크의 모든 파티션이 들어갑니다. 약 {4}분 걸립니다.",
    "{1} partition(s) could not be looked into, so they are copied whole.": "파티션 {1}개는 안을 읽을 수 없어 통째로 복사합니다.",
    "Copying {1}": "{1} 복사 중",
    "From the disc to the {1}": "디스크에서 {1}(으)로",
    "Stop copying {1}?": "{1} 복사를 중지할까요?",
    "What is copied so far is deleted. It can be copied again later, from the start.": "지금까지 복사한 내용은 삭제됩니다. 나중에 처음부터 다시 복사할 수 있습니다.",
    "{1} is already on the {2}: {3}": "{1}은(는) 이미 {2}에 있습니다: {3}",
    "{1} could not be copied: {2}. Nothing was kept.": "{1}을(를) 복사할 수 없었습니다: {2}. 아무것도 남기지 않았습니다.",
    "{1} is copied to the {2}. It is on Home now, and plays without the disc.": "{1}을(를) {2}에 복사했습니다. 이제 홈에 있고, 디스크 없이 플레이할 수 있습니다.",
    "Copying a disc needs a real Wii: Dolphin can't read a whole disc.": "디스크를 복사하려면 실제 Wii가 필요합니다. Dolphin은 디스크 전체를 읽을 수 없습니다.",
    "The menu runs under IOS{1}, which is not d2x, so it can't read a whole disc. Choose IOS 58 or a d2x cIOS in Settings > Menu > Menu IOS, start RiftWii again, then choose Copy a game disc.": "메뉴가 d2x가 아닌 IOS{1}에서 실행 중이라 디스크 전체를 읽을 수 없습니다. 설정 > 메뉴 > 메뉴 IOS에서 IOS 58이나 d2x cIOS를 고르고 RiftWii를 다시 시작한 뒤 게임 디스크 복사를 선택하세요.",
    "Settings > Menu > Menu IOS is set to IOS{1}, which takes effect the next time RiftWii starts. Start RiftWii again, then choose Copy a game disc.": "설정 > 메뉴 > 메뉴 IOS가 IOS{1}(으)로 되어 있지만, RiftWii를 다음에 시작할 때부터 적용됩니다. RiftWii를 다시 시작한 뒤 게임 디스크 복사를 선택하세요.",
    "The USB drive is not FAT32 (NTFS, for example), and a copy can only go to a FAT32 USB drive or the SD card.": "USB 드라이브가 FAT32가 아닙니다(NTFS 등). 복사는 FAT32 USB 드라이브나 SD 카드에만 할 수 있습니다.",
    "The USB drive is not FAT32, so the copy goes to the SD card.": "USB 드라이브가 FAT32가 아니라서 SD 카드에 복사합니다.",
    "{1} is copied to the {2}, and plays without the disc. It is on Home once Settings > Drives > Games on the SD card is set to Look for them.": "{1}을(를) {2}에 복사했습니다. 디스크 없이 플레이할 수 있습니다. 설정 > 드라이브 > SD 카드의 게임을 찾기로 설정하면 홈에 표시됩니다.",
    "{1} is copied to the {2}, and plays without the disc. It is on Home once Settings > Home > Games from is set to All games.": "{1}을(를) {2}에 복사했습니다. 디스크 없이 플레이할 수 있습니다. 설정 > 홈 > 게임 위치를 모든 게임으로 설정하면 홈에 표시됩니다.",
    "{1} is copied to the {2}, and plays without the disc. Parental controls hide it on Home: its age rating is above the highest age allowed.": "{1}을(를) {2}에 복사했습니다. 디스크 없이 플레이할 수 있습니다. 자녀 보호 기능 때문에 홈에 표시되지 않습니다. 연령 등급이 허용된 최대 연령보다 높습니다.",
    "{1} is copied to the {2}, and plays without the disc. To see it on Home, choose Show > All games.": "{1}을(를) {2}에 복사했습니다. 디스크 없이 플레이할 수 있습니다. 홈에서 보려면 표시 > 모든 게임을 고르세요.",
})
MORE["fr"].update({
    "Copy a game disc": "Copier un disque de jeu",
    "Reading a whole disc needs a d2x cIOS, and this Wii has none. Install d2x (wii.hacks.guide/cios), then try again.": "Lire un disque entier demande un cIOS d2x, et cette Wii n'en a pas. Installez d2x (wii.hacks.guide/cios), puis réessayez.",
    "The Wii's own IOS reads only the start of a disc. RiftWii restarts under IOS{1} (d2x) for this session; then choose Copy a game disc again.": "L'IOS de la Wii ne lit que le début d'un disque. RiftWii redémarre sous l'IOS{1} (d2x) pour cette session ; choisissez ensuite de nouveau Copier un disque de jeu.",
    "The menu runs under IOS{1} for this session, to copy a game disc. Settings > Drives > Copy a game disc.": "Le menu tourne sous l'IOS{1} pour cette session, pour copier un disque de jeu. Paramètres > Supports > Copier un disque de jeu.",
    "There is no SD card or FAT32 USB drive to copy the disc to.": "Il n'y a ni carte SD ni disque USB FAT32 où copier le disque.",
    "The disc can't be copied: {1}": "Le disque ne peut pas être copié : {1}",
    "Where should {1} go? It needs {2}.": "Où copier {1} ? Il faut {2}.",
    "{1} free": "{1} libres",
    "{1} needs {2}, and the {3} has {4} free.": "{1} demande {2}, et il reste {4} sur : {3}.",
    "Copy {1} ({2}) to {3}? Every partition of the disc goes in: the game, the system update and any channel. This takes about {4} minutes.": "Copier {1} ({2}) dans {3} ? Toutes les partitions du disque sont copiées : le jeu, la mise à jour du système et toute chaîne. Cela prend environ {4} minutes.",
    "{1} partition(s) could not be looked into, so they are copied whole.": "{1} partition(s) n'ont pas pu être lues de l'intérieur : elles sont copiées en entier.",
    "Copying {1}": "Copie de {1}",
    "From the disc to the {1}": "Du disque vers : {1}",
    "Stop copying {1}?": "Arrêter la copie de {1} ?",
    "What is copied so far is deleted. It can be copied again later, from the start.": "Ce qui a été copié est supprimé. Vous pourrez le recopier plus tard, depuis le début.",
    "{1} is already on the {2}: {3}": "{1} est déjà sur : {2} ({3})",
    "{1} could not be copied: {2}. Nothing was kept.": "{1} n'a pas pu être copié : {2}. Rien n'a été gardé.",
    "{1} is copied to the {2}. It is on Home now, and plays without the disc.": "{1} est copié sur : {2}. Il est dans l'Accueil et se joue sans le disque.",
    "Copying a disc needs a real Wii: Dolphin can't read a whole disc.": "Copier un disque demande une vraie Wii : Dolphin ne peut pas lire un disque entier.",
    "The menu runs under IOS{1}, which is not d2x, so it can't read a whole disc. Choose IOS 58 or a d2x cIOS in Settings > Menu > Menu IOS, start RiftWii again, then choose Copy a game disc.": "Le menu tourne sous l'IOS{1}, qui n'est pas un d2x : il ne peut pas lire un disque entier. Choisissez l'IOS 58 ou un cIOS d2x dans Paramètres > Menu > IOS du menu, relancez RiftWii, puis choisissez Copier un disque de jeu.",
    "Settings > Menu > Menu IOS is set to IOS{1}, which takes effect the next time RiftWii starts. Start RiftWii again, then choose Copy a game disc.": "Paramètres > Menu > IOS du menu est réglé sur l'IOS{1}, qui prend effet au prochain lancement de RiftWii. Relancez RiftWii, puis choisissez Copier un disque de jeu.",
    "The USB drive is not FAT32 (NTFS, for example), and a copy can only go to a FAT32 USB drive or the SD card.": "Le disque USB n'est pas en FAT32 (il est en NTFS, par exemple), et une copie ne peut aller que sur un disque USB FAT32 ou la carte SD.",
    "The USB drive is not FAT32, so the copy goes to the SD card.": "Le disque USB n'est pas en FAT32 : la copie va sur la carte SD.",
    "{1} is copied to the {2}, and plays without the disc. It is on Home once Settings > Drives > Games on the SD card is set to Look for them.": "{1} est copié sur : {2}, et se joue sans le disque. Il apparaît dans l'Accueil quand Paramètres > Supports > Jeux sur la carte SD est sur Les chercher.",
    "{1} is copied to the {2}, and plays without the disc. It is on Home once Settings > Home > Games from is set to All games.": "{1} est copié sur : {2}, et se joue sans le disque. Il apparaît dans l'Accueil quand Paramètres > Accueil > Jeux depuis est sur Tous les jeux.",
    "{1} is copied to the {2}, and plays without the disc. Parental controls hide it on Home: its age rating is above the highest age allowed.": "{1} est copié sur : {2}, et se joue sans le disque. Le contrôle parental le masque dans l'Accueil : sa classification par âge dépasse l'âge maximal autorisé.",
    "{1} is copied to the {2}, and plays without the disc. To see it on Home, choose Show > All games.": "{1} est copié sur : {2}, et se joue sans le disque. Pour le voir dans l'Accueil, choisissez Afficher > Tous les jeux.",
})


# Parental controls (riftwii/parental.hpp): the PIN pad, Settings' page and the game page's lock.
T.update({
    "Parental controls": ("Control parental", "ペアレンタルコントロール", "Controle dos pais", "Controllo genitori"),
    "Parental controls PIN": ("PIN del control parental", "ペアレンタルコントロールのPIN", "PIN do controle dos pais", "PIN del controllo genitori"),
    "Wrong PIN": ("PIN incorrecto", "PINがちがいます", "PIN incorreto", "PIN errato"),
    "That is not the parental controls PIN.": ("Ese no es el PIN del control parental.", "ペアレンタルコントロールのPINではありません。", "Esse não é o PIN do controle dos pais.", "Questo non è il PIN del controllo genitori."),
    "This game has no known age rating, and parental controls lock games without one. Type the PIN to play it.": ("Este juego no tiene una clasificación por edad conocida, y el control parental bloquea los juegos sin ella. Escribe el PIN para jugar.", "このゲームは対象年れいがわからず、ペアレンタルコントロールはそういうゲームをロックしています。遊ぶにはPINを入力してください。", "Este jogo não tem uma classificação etária conhecida, e o controle dos pais bloqueia os jogos sem ela. Digite o PIN para jogar.", "Questo gioco non ha una classificazione per età nota, e il controllo genitori blocca i giochi senza. Inserisci il PIN per giocare."),
    "This game's age rating could not be read, so parental controls lock it. Type the PIN to play it.": ("No se pudo leer la clasificación por edad de este juego, así que el control parental lo bloquea. Escribe el PIN para jugar.", "このゲームの対象年れいを読み込めなかったため、ペアレンタルコントロールがロックしています。遊ぶにはPINを入力してください。", "Não foi possível ler a classificação etária deste jogo, então o controle dos pais o bloqueia. Digite o PIN para jogar.", "Non è stato possibile leggere la classificazione per età di questo gioco, quindi il controllo genitori lo blocca. Inserisci il PIN per giocare."),
    "This game's age rating is above what parental controls allow. Type the PIN to play it.": ("La clasificación por edad de este juego supera lo que permite el control parental. Escribe el PIN para jugar.", "このゲームの対象年れいは、ペアレンタルコントロールでみとめられた年れいより上です。遊ぶにはPINを入力してください。", "A classificação etária deste jogo passa do que o controle dos pais permite. Digite o PIN para jogar.", "La classificazione per età di questo gioco supera quanto permesso dal controllo genitori. Inserisci il PIN per giocare."),
    "Type the PIN to change parental controls.": ("Escribe el PIN para cambiar el control parental.", "ペアレンタルコントロールを変更するにはPINを入力してください。", "Digite o PIN para mudar o controle dos pais.", "Inserisci il PIN per modificare il controllo genitori."),
    "New PIN": ("PIN nuevo", "新しいPIN", "Novo PIN", "Nuovo PIN"),
    "Type the new PIN again": ("Vuelve a escribir el PIN nuevo", "新しいPINをもう一度入力", "Digite o novo PIN de novo", "Inserisci di nuovo il nuovo PIN"),
    "PIN not changed": ("PIN sin cambiar", "PINは変更されていません", "PIN não mudado", "PIN non cambiato"),
    "Lock them": ("Bloquearlos", "ロックする", "Bloquear", "Bloccali"),
    "Hide them": ("Ocultarlos", "かくす", "Esconder", "Nascondili"),
    "Treat as too old": ("Tratar como no aptos", "対象外として扱う", "Tratar como não permitidos", "Trattali come non adatti"),
    "Allow": ("Permitir", "そのまま遊べる", "Permitir", "Consenti"),
    "PIN": ("PIN", "PIN", "PIN", "PIN"),
    "Set": ("Poner", "設定", "Definir", "Imposta"),
    "Games rated too old": ("Juegos para mayores", "対象年れいが上のゲーム", "Jogos para mais velhos", "Giochi per età superiori"),
    "Highest age allowed": ("Edad máxima permitida", "遊べるいちばん上の年れい", "Idade máxima permitida", "Età massima consentita"),
    "Games with no rating": ("Juegos sin clasificación", "対象年れいがないゲーム", "Jogos sem classificação", "Giochi senza classificazione"),
    "Turn off parental controls": ("Desactivar el control parental", "ペアレンタルコントロールをオフにする", "Desligar o controle dos pais", "Disattiva il controllo genitori"),
    "Turn off": ("Desactivar", "オフにする", "Desligar", "Disattiva"),
    "Parental controls are on": ("El control parental está activado", "ペアレンタルコントロールがオンになりました", "O controle dos pais está ligado", "Il controllo genitori è attivo"),
    "Turn off parental controls?": ("¿Desactivar el control parental?", "ペアレンタルコントロールをオフにしますか？", "Desligar o controle dos pais?", "Disattivare il controllo genitori?"),
    "Every game can be started without the PIN again.": ("Todos los juegos se podrán volver a iniciar sin el PIN.", "すべてのゲームがPINなしで始められるようになります。", "Todos os jogos poderão ser iniciados sem o PIN de novo.", "Tutti i giochi potranno di nuovo essere avviati senza PIN."),
    "Ask for the PIN": ("Pedir el PIN", "PINをきく", "Pedir o PIN", "Chiedi il PIN"),
    "No PIN": ("Sin PIN", "PINなし", "Sem PIN", "Senza PIN"),
    "Shown": ("Visibles", "表示する", "Visíveis", "Visibili"),
    "Hidden": ("Ocultos", "かくす", "Escondidos", "Nascosti"),
    "HOME Menu buttons": ("Botones del menú HOME", "HOMEメニューのボタン", "Botões do menu HOME", "Pulsanti del menu HOME"),
    "Type the PIN to leave for the Homebrew Channel.": ("Escribe el PIN para ir al Homebrew Channel.", "Homebrew Channelに行くにはPINを入力してください。", "Digite o PIN para ir ao Homebrew Channel.", "Inserisci il PIN per andare all'Homebrew Channel."),
    "Type the PIN to leave for Priiloader.": ("Escribe el PIN para ir a Priiloader.", "Priiloaderに行くにはPINを入力してください。", "Digite o PIN para ir ao Priiloader.", "Inserisci il PIN per andare a Priiloader."),
    "Type the PIN to restart the Wii.": ("Escribe el PIN para reiniciar la Wii.", "Wiiを再起動するにはPINを入力してください。", "Digite o PIN para reiniciar o Wii.", "Inserisci il PIN per riavviare la Wii."),
    "Type the PIN to open Settings.": ("Escribe el PIN para abrir los Ajustes.", "設定を開くにはPINを入力してください。", "Digite o PIN para abrir as Configurações.", "Inserisci il PIN per aprire le Impostazioni."),
})
KO.update({
    "Parental controls": "자녀 보호 기능",
    "Parental controls PIN": "자녀 보호 기능 PIN",
    "Wrong PIN": "PIN이 틀렸습니다",
    "That is not the parental controls PIN.": "자녀 보호 기능의 PIN이 아닙니다.",
    "This game has no known age rating, and parental controls lock games without one. Type the PIN to play it.": "이 게임은 연령 등급을 알 수 없고, 자녀 보호 기능이 등급 없는 게임을 잠그고 있습니다. 플레이하려면 PIN을 입력하세요.",
    "This game's age rating could not be read, so parental controls lock it. Type the PIN to play it.": "이 게임의 연령 등급을 읽을 수 없어 자녀 보호 기능이 잠갔습니다. 플레이하려면 PIN을 입력하세요.",
    "This game's age rating is above what parental controls allow. Type the PIN to play it.": "이 게임의 연령 등급은 자녀 보호 기능이 허용하는 나이보다 높습니다. 플레이하려면 PIN을 입력하세요.",
    "Type the PIN to change parental controls.": "자녀 보호 기능을 바꾸려면 PIN을 입력하세요.",
    "New PIN": "새 PIN",
    "Type the new PIN again": "새 PIN을 다시 입력",
    "PIN not changed": "PIN이 바뀌지 않았습니다",
    "Lock them": "잠그기",
    "Hide them": "숨기기",
    "Treat as too old": "허용 안 함으로 취급",
    "Allow": "허용",
    "PIN": "PIN",
    "Set": "설정",
    "Games rated too old": "연령 등급이 높은 게임",
    "Highest age allowed": "허용할 최고 나이",
    "Games with no rating": "등급이 없는 게임",
    "Turn off parental controls": "자녀 보호 기능 끄기",
    "Turn off": "끄기",
    "Parental controls are on": "자녀 보호 기능이 켜졌습니다",
    "Turn off parental controls?": "자녀 보호 기능을 끌까요?",
    "Ask for the PIN": "PIN 묻기",
    "No PIN": "PIN 없음",
    "Shown": "표시",
    "Hidden": "숨김",
    "HOME Menu buttons": "HOME 메뉴 버튼",
    "Type the PIN to leave for the Homebrew Channel.": "홈브류 채널로 가려면 PIN을 입력하세요.",
    "Type the PIN to leave for Priiloader.": "Priiloader로 가려면 PIN을 입력하세요.",
    "Type the PIN to restart the Wii.": "Wii를 재시작하려면 PIN을 입력하세요.",
    "Type the PIN to open Settings.": "설정을 열려면 PIN을 입력하세요.",
    "Every game can be started without the PIN again.": "모든 게임을 다시 PIN 없이 시작할 수 있습니다.",
})
FR.update({
    "Parental controls": "Contrôle parental",
    "Parental controls PIN": "Code PIN du contrôle parental",
    "Wrong PIN": "Code PIN incorrect",
    "That is not the parental controls PIN.": "Ce n'est pas le code PIN du contrôle parental.",
    "This game has no known age rating, and parental controls lock games without one. Type the PIN to play it.": "Ce jeu n'a pas de classification d'âge connue, et le contrôle parental verrouille les jeux sans classification. Entrez le code PIN pour y jouer.",
    "This game's age rating could not be read, so parental controls lock it. Type the PIN to play it.": "La classification d'âge de ce jeu n'a pas pu être lue, donc le contrôle parental le verrouille. Entrez le code PIN pour y jouer.",
    "This game's age rating is above what parental controls allow. Type the PIN to play it.": "La classification d'âge de ce jeu dépasse ce qu'autorise le contrôle parental. Entrez le code PIN pour y jouer.",
    "Type the PIN to change parental controls.": "Entrez le code PIN pour modifier le contrôle parental.",
    "New PIN": "Nouveau code PIN",
    "Type the new PIN again": "Entrez de nouveau le nouveau code PIN",
    "PIN not changed": "Code PIN inchangé",
    "Lock them": "Les verrouiller",
    "Hide them": "Les masquer",
    "Treat as too old": "Traiter comme trop âgés",
    "Allow": "Autoriser",
    "PIN": "Code PIN",
    "Set": "Définir",
    "Games rated too old": "Jeux pour plus âgés",
    "Highest age allowed": "Âge maximum autorisé",
    "Games with no rating": "Jeux sans classification",
    "Turn off parental controls": "Désactiver le contrôle parental",
    "Turn off": "Désactiver",
    "Parental controls are on": "Le contrôle parental est activé",
    "Turn off parental controls?": "Désactiver le contrôle parental ?",
    "Every game can be started without the PIN again.": "Tous les jeux pourront de nouveau être lancés sans le code PIN.",
    "Ask for the PIN": "Demander le code PIN",
    "No PIN": "Sans code PIN",
    "Shown": "Affichés",
    "Hidden": "Masqués",
    "HOME Menu buttons": "Boutons du menu HOME",
    "Type the PIN to leave for the Homebrew Channel.": "Saisissez le code PIN pour aller à la Chaîne Homebrew.",
    "Type the PIN to leave for Priiloader.": "Saisissez le code PIN pour aller à Priiloader.",
    "Type the PIN to restart the Wii.": "Saisissez le code PIN pour redémarrer la Wii.",
    "Type the PIN to open Settings.": "Saisissez le code PIN pour ouvrir les Paramètres.",
})

# Two discs that are not games (007E01, RAAE01) and new PINs a child would guess first.
T.update({
    "Are you sure you want to continue?": ("¿Seguro que quieres continuar?", "本当につづけますか？", "Tem certeza de que quer continuar?", "Vuoi davvero continuare?"),
    "This disc is intended to erase your Wii's system memory. You really shouldn't be opening this unless you know what you're doing.": ("Este disco está hecho para borrar la memoria del sistema de tu Wii. De verdad no deberías abrirlo a menos que sepas lo que haces.", "このディスクは、Wiiの本体メモリーを消すためのものです。何をしているかわかっていないなら、本当にひらかないほうがいいです。", "Este disco foi feito para apagar a memória do sistema do seu Wii. Você realmente não deveria abri-lo a menos que saiba o que está fazendo.", "Questo disco serve a cancellare la memoria di sistema della tua Wii. Non dovresti proprio aprirlo, a meno che tu non sappia cosa stai facendo."),
    "Inserting the Wii Startup Disc doesn't have any effect on your Wii. Your Wii already has started up. You really shouldn't be opening this unless you know what you're doing.": ("Insertar el disco de inicio de Wii no tiene ningún efecto en tu Wii. Tu Wii ya se ha iniciado. De verdad no deberías abrirlo a menos que sepas lo que haces.", "Wiiスタートアップディスクを入れても、Wiiには何もおきません。Wiiはもうスタートしています。何をしているかわかっていないなら、本当にひらかないほうがいいです。", "Inserir o Disco de Inicialização do Wii não tem efeito nenhum no seu Wii. Seu Wii já foi iniciado. Você realmente não deveria abri-lo a menos que saiba o que está fazendo.", "Inserire il disco di avvio Wii non ha alcun effetto sulla tua Wii. La tua Wii si è già avviata. Non dovresti proprio aprirlo, a meno che tu non sappia cosa stai facendo."),
    "Well, I warned you.\nI hope you made a NAND backup.": ("Bueno, te lo advertí.\nEspero que hayas hecho una copia de seguridad de la NAND.", "まあ、ちゃんと言いましたからね。\nNANDのバックアップをとってあるといいですね。", "Bem, eu avisei.\nEspero que você tenha feito um backup da NAND.", "Beh, ti avevo avvisato.\nSpero che tu abbia fatto un backup della NAND."),
    "Not started": ("No se ha iniciado", "スタートしませんでした", "Não iniciado", "Non avviato"),
    "If you actually considered launching that, you are really bored. Consider using RiftWii to play actual games instead.": ("Si de verdad pensaste en iniciar eso, estás muy aburrido. Mejor usa RiftWii para jugar a juegos de verdad.", "本当にそれをスタートしようと思ったなら、そうとうヒマですね。かわりにRiftWiiで本物のゲームを遊びましょう。", "Se você realmente pensou em iniciar isso, está muito entediado. Que tal usar o RiftWii para jogar jogos de verdade?", "Se hai davvero pensato di avviarlo, ti stai proprio annoiando. Usa piuttosto RiftWii per giocare a dei veri giochi."),
    "I think your kids are going to guess the passcode correctly. Are you sure you want to use it?": ("Creo que tus hijos van a adivinar este código. ¿Seguro que quieres usarlo?", "このPINは、こどもに当てられてしまうと思います。本当にこのPINにしますか？", "Acho que seus filhos vão adivinhar essa senha. Tem certeza de que quer usá-la?", "Penso che i tuoi figli indovineranno questo codice. Vuoi davvero usarlo?"),
    "If your kid is a hacker, they're going to guess the passcode correctly. Are you sure you want to use it?": ("Si tu hijo es un hacker, va a adivinar este código. ¿Seguro que quieres usarlo?", "こどもがハッカーなら、このPINは当てられてしまいます。本当にこのPINにしますか？", "Se seu filho for um hacker, ele vai adivinhar essa senha. Tem certeza de que quer usá-la?", "Se tuo figlio è un hacker, indovinerà questo codice. Vuoi davvero usarlo?"),
})
KO.update({
    "Are you sure you want to continue?": "정말 계속할까요?",
    "This disc is intended to erase your Wii's system memory. You really shouldn't be opening this unless you know what you're doing.": "이 디스크는 Wii의 본체 메모리를 지우기 위한 것입니다. 무엇을 하는지 잘 모른다면 정말 열지 않는 게 좋습니다.",
    "Inserting the Wii Startup Disc doesn't have any effect on your Wii. Your Wii already has started up. You really shouldn't be opening this unless you know what you're doing.": "Wii 스타트업 디스크를 넣어도 Wii에는 아무 효과가 없습니다. Wii는 이미 시작되었습니다. 무엇을 하는지 잘 모른다면 정말 열지 않는 게 좋습니다.",
    "Well, I warned you.\nI hope you made a NAND backup.": "분명히 경고했습니다.\nNAND 백업을 해 두었기를 바랍니다.",
    "Not started": "시작하지 않았습니다",
    "If you actually considered launching that, you are really bored. Consider using RiftWii to play actual games instead.": "정말 그걸 실행하려고 했다면 엄청 심심하신가 봅니다. 대신 RiftWii로 진짜 게임을 플레이해 보세요.",
    "I think your kids are going to guess the passcode correctly. Are you sure you want to use it?": "아이들이 이 비밀번호를 맞힐 것 같습니다. 정말 이 비밀번호를 사용할까요?",
    "If your kid is a hacker, they're going to guess the passcode correctly. Are you sure you want to use it?": "아이가 해커라면 이 비밀번호를 맞힐 겁니다. 정말 이 비밀번호를 사용할까요?",
})
FR.update({
    "Are you sure you want to continue?": "Voulez-vous vraiment continuer ?",
    "This disc is intended to erase your Wii's system memory. You really shouldn't be opening this unless you know what you're doing.": "Ce disque sert à effacer la mémoire système de votre Wii. Vous ne devriez vraiment pas l'ouvrir, sauf si vous savez ce que vous faites.",
    "Inserting the Wii Startup Disc doesn't have any effect on your Wii. Your Wii already has started up. You really shouldn't be opening this unless you know what you're doing.": "Insérer le disque de démarrage Wii n'a aucun effet sur votre Wii. Votre Wii a déjà démarré. Vous ne devriez vraiment pas l'ouvrir, sauf si vous savez ce que vous faites.",
    "Well, I warned you.\nI hope you made a NAND backup.": "Bon, je vous aurai prévenu.\nJ'espère que vous avez fait une sauvegarde de la NAND.",
    "Not started": "Pas lancé",
    "If you actually considered launching that, you are really bored. Consider using RiftWii to play actual games instead.": "Si vous avez vraiment pensé à lancer ça, vous vous ennuyez beaucoup. Utilisez plutôt RiftWii pour jouer à de vrais jeux.",
    "I think your kids are going to guess the passcode correctly. Are you sure you want to use it?": "Je pense que vos enfants vont deviner ce code. Voulez-vous vraiment l'utiliser ?",
    "If your kid is a hacker, they're going to guess the passcode correctly. Are you sure you want to use it?": "Si votre enfant est un hacker, il va deviner ce code. Voulez-vous vraiment l'utiliser ?",
})


# Settings pages: each row's line in plain words, when a change takes
# effect, advanced settings and Settings' search.
T.update({
    '1 setting': ('1 ajuste', '1件の設定', '1 configuração', '1 impostazione'),
    '{1} settings': ('{1} ajustes', '{1}件の設定', '{1} configurações', '{1} impostazioni'),
    '12-hour or 24-hour time.': ('Hora de 12 o de 24 horas.', '12時間表示か24時間表示か。', 'Hora de 12 ou de 24 horas.', 'Orario a 12 o a 24 ore.'),
    'A short tour of RiftWii.': ('Un breve recorrido por RiftWii.', 'RiftWiiの簡単な案内です。', 'Um breve tour pelo RiftWii.', 'Un breve giro di RiftWii.'),
    'A white box behind channel banners.': ('Un cuadro blanco detrás de los banners de canales.', 'チャンネルのバナーの後ろに白い枠を表示します。', 'Uma caixa branca atrás dos banners dos canais.', 'Un riquadro bianco dietro i banner dei canali.'),
    'Blinks the disc slot while a game loads.': ('La ranura del disco parpadea mientras carga un juego.', 'ゲームの読み込み中にディスクスロットを点滅させます。', 'A entrada de disco pisca enquanto um jogo carrega.', 'La fessura del disco lampeggia mentre un gioco si carica.'),
    'Checks that the Wii is online.': ('Comprueba que la Wii está conectada.', 'Wiiがオンラインかどうか確認します。', 'Verifica se o Wii está online.', 'Controlla che la Wii sia online.'),
    'Copies GameCube saves before each game starts.': ('Copia las partidas de GameCube antes de iniciar cada juego.', 'ゲームを始める前にゲームキューブのセーブをコピーします。', 'Copia os saves do GameCube antes de cada jogo começar.', 'Copia i salvataggi GameCube prima che parta ogni gioco.'),
    'Copies a Wii disc to your USB drive or SD card.': ('Copia un disco de Wii a tu unidad USB o tarjeta SD.', 'Wiiのディスクを USBドライブかSDカードにコピーします。', 'Copia um disco de Wii para seu drive USB ou cartão SD.', "Copia un disco Wii sull'unità USB o sulla scheda SD."),
    'Copies network packs again on the next launch.': ('Vuelve a copiar los packs de red en el próximo inicio.', '次の起動時にネットワークパックを再コピーします。', 'Copia os pacotes de rede de novo na próxima inicialização.', 'Ricopia i pacchetti di rete al prossimo avvio.'),
    'Copy controller layouts from Nintendont.': ('Copia las configuraciones de mando de Nintendont.', 'Nintendontのコントローラー設定をコピーします。', 'Copie os layouts de controle do Nintendont.', 'Copia le configurazioni dei controller da Nintendont.'),
    'Copy your saves over from Nintendont.': ('Trae tus partidas de Nintendont.', 'Nintendontのセーブをコピーします。', 'Traga seus saves do Nintendont.', 'Copia i tuoi salvataggi da Nintendont.'),
    'Counts the games you play, for Recently played.': ('Cuenta los juegos que juegas, para Jugados recientemente.', '遊んだゲームを数えます（最近遊んだゲーム用）。', 'Conta os jogos que você joga, para Jogados recentemente.', 'Conta i giochi a cui giochi, per Giocati di recente.'),
    'Default options for installed emulators.': ('Opciones por defecto de los emuladores instalados.', 'インストールしたエミュレーターの標準の設定です。', 'Opções padrão dos emuladores instalados.', 'Opzioni predefinite degli emulatori installati.'),
    'Download themes made by the community.': ('Descarga temas hechos por la comunidad.', 'コミュニティが作ったテーマをダウンロードします。', 'Baixe temas feitos pela comunidade.', 'Scarica temi creati dalla comunità.'),
    "Downloads covers Home doesn't have yet.": ('Descarga las carátulas que Inicio aún no tiene.', 'ホームにまだないカバーをダウンロードします。', 'Baixa as capas que o Início ainda não tem.', 'Scarica le copertine che la Home non ha ancora.'),
    'Downloads covers for emulator games.': ('Descarga carátulas para los juegos de emuladores.', 'エミュレーターのゲームのカバーをダウンロードします。', 'Baixa capas para jogos de emuladores.', 'Scarica le copertine dei giochi per emulatori.'),
    'Downloads the newest game names.': ('Descarga los nombres de juegos más recientes.', '最新のゲーム名をダウンロードします。', 'Baixa os nomes de jogos mais recentes.', 'Scarica i nomi dei giochi più recenti.'),
    'Draws the menu for a 4:3 or a 16:9 TV.': ('Dibuja el menú para una TV 4:3 o 16:9.', '4:3か16:9のテレビに合わせてメニューを表示します。', 'Desenha o menu para uma TV 4:3 ou 16:9.', 'Disegna il menu per una TV 4:3 o 16:9.'),
    'Extra covers from SteamGridDB.': ('Carátulas extra de SteamGridDB.', 'SteamGridDBの追加のカバーです。', 'Capas extras do SteamGridDB.', 'Copertine extra da SteamGridDB.'),
    'Finds mod packs shared from a PC.': ('Encuentra packs de mods compartidos desde un PC.', 'PCから共有されたModパックを探します。', 'Encontra pacotes de mods compartilhados de um PC.', 'Trova i pacchetti di mod condivisi da un PC.'),
    'Fix worn sticks and triggers.': ('Corrige palancas y gatillos desgastados.', 'すり減ったスティックやトリガーを直します。', 'Corrija direcionais e gatilhos gastos.', 'Correggi levette e grilletti usurati.'),
    'GameCube controllers through a USB adapter.': ('Mandos de GameCube con un adaptador USB.', 'USBアダプター経由のゲームキューブコントローラーです。', 'Controles de GameCube por um adaptador USB.', 'Controller GameCube tramite un adattatore USB.'),
    'How games look on Home.': ('Cómo se ven los juegos en Inicio.', 'ホームでのゲームの見た目です。', 'Como os jogos aparecem no Início.', 'Come appaiono i giochi nella Home.'),
    "How loud the menu's clicks are.": ('El volumen de los clics del menú.', 'メニューのクリック音の大きさです。', 'O volume dos cliques do menu.', 'Il volume dei clic del menu.'),
    "How round the Channels view's tiles are.": ('Lo redondeadas que son las fichas de la vista Canales.', 'チャンネル表示のタイルの角の丸さです。', 'O quanto os blocos da visão Canais são arredondados.', 'Quanto sono arrotondati i riquadri della vista Canali.'),
    'How to set up a USB drive.': ('Cómo preparar una unidad USB.', 'USBドライブの準備のしかたです。', 'Como preparar um drive USB.', "Come preparare un'unità USB."),
    "How wide the game's picture is drawn.": ('El ancho con que se dibuja la imagen del juego.', 'ゲーム画面を描く横幅です。', 'A largura com que a imagem do jogo é desenhada.', "La larghezza con cui viene disegnata l'immagine del gioco."),
    'Install WADs, or copy saves and Miis.': ('Instala WAD o copia partidas y Miis.', 'WADのインストールや、セーブとMiiのコピーをします。', 'Instale WADs ou copie saves e Miis.', 'Installa WAD o copia salvataggi e Mii.'),
    'Keeps the music playing while a game starts.': ('Sigue la música mientras arranca un juego.', 'ゲームの起動中も音楽を流し続けます。', 'Mantém a música tocando enquanto um jogo inicia.', 'Continua la musica mentre parte un gioco.'),
    'Lets GameCube controllers rumble.': ('Permite que los mandos de GameCube vibren.', 'ゲームキューブコントローラーを振動させます。', 'Permite que os controles de GameCube vibrem.', 'Permette ai controller GameCube di vibrare.'),
    'Lets RiftWii download names, covers and updates.': ('Permite a RiftWii descargar nombres, carátulas y actualizaciones.', 'RiftWiiがゲーム名やカバー、更新をダウンロードできるようにします。', 'Permite que o RiftWii baixe nomes, capas e atualizações.', 'Permette a RiftWii di scaricare nomi, copertine e aggiornamenti.'),
    'Lets Wii Remotes rumble.': ('Permite que los mandos de Wii vibren.', 'Wiiリモコンを振動させます。', 'Permite que os Wii Remotes vibrem.', 'Permette ai Wii Remote di vibrare.'),
    "Lists the Wii's own channels on Home too.": ('Muestra también los canales propios de la Wii en Inicio.', 'Wii本体のチャンネルもホームに並べます。', 'Mostra também os canais do próprio Wii no Início.', 'Mostra anche i canali della Wii nella Home.'),
    'Lock games by age rating with a PIN.': ('Bloquea juegos por edad con un PIN.', '年齢区分ごとにゲームを暗証番号でロックします。', 'Bloqueie jogos por classificação etária com um PIN.', 'Blocca i giochi per età con un PIN.'),
    'Makes games use 4:3 or widescreen.': ('Hace que los juegos usen 4:3 o pantalla ancha.', 'ゲームを4:3かワイドで表示させます。', 'Faz os jogos usarem 4:3 ou tela larga.', 'Fa usare ai giochi il 4:3 o il formato largo.'),
    'More folders to look for games in.': ('Más carpetas donde buscar juegos.', 'ゲームを探す追加のフォルダーです。', 'Mais pastas onde procurar jogos.', 'Altre cartelle in cui cercare giochi.'),
    'No d2x cIOS was found.': ('No se encontró ningún cIOS d2x.', 'd2x cIOSが見つかりませんでした。', 'Nenhum cIOS d2x foi encontrado.', 'Nessun cIOS d2x trovato.'),
    'No settings match "{1}".': ('Ningún ajuste coincide con "{1}".', '「{1}」に合う設定はありません。', 'Nenhuma configuração corresponde a "{1}".', 'Nessuna impostazione corrisponde a "{1}".'),
    "Plays a game's banner music on its page.": ('Reproduce la música del banner de un juego en su página.', 'ゲームのページでバナーの音楽を流します。', 'Toca a música do banner de um jogo na página dele.', 'Riproduce la musica del banner di un gioco nella sua pagina.'),
    'Plays music while the menu is open.': ('Reproduce música mientras el menú está abierto.', 'メニューを開いている間、音楽を流します。', 'Toca música enquanto o menu está aberto.', 'Riproduce musica mentre il menu è aperto.'),
    'Puts every setting back as it came.': ('Devuelve todos los ajustes a como venían.', 'すべての設定を最初の状態に戻します。', 'Volta todas as configurações ao padrão.', "Riporta ogni impostazione com'era all'inizio."),
    'Reads your drives again.': ('Vuelve a leer tus unidades.', 'ドライブをもう一度読み込みます。', 'Lê seus drives de novo.', 'Rilegge le tue unità.'),
    "Removes black bars at the picture's edges.": ('Quita las barras negras de los bordes de la imagen.', '画面の端の黒い帯を取り除きます。', 'Remove as barras pretas nas bordas da imagem.', "Rimuove le bande nere ai bordi dell'immagine."),
    'Removes your SteamGridDB key.': ('Borra tu clave de SteamGridDB.', 'SteamGridDBのキーを削除します。', 'Remove sua chave do SteamGridDB.', 'Rimuove la tua chiave SteamGridDB.'),
    'Search settings': ('Buscar ajustes', '設定を検索', 'Buscar configurações', 'Cerca impostazioni'),
    'See what your USB controllers are pressing.': ('Mira qué pulsan tus mandos USB.', 'USBコントローラーで押しているボタンを見ます。', 'Veja o que seus controles USB estão apertando.', 'Guarda cosa premono i tuoi controller USB.'),
    "Sends RiftWii's log to a USB Gecko.": ('Envía el registro de RiftWii a un USB Gecko.', 'RiftWiiのログをUSB Geckoに送ります。', 'Envia o registro do RiftWii para um USB Gecko.', 'Invia il registro di RiftWii a un USB Gecko.'),
    'Sends a report to help fix a problem.': ('Envía un informe para ayudar a arreglar un problema.', '問題を直すための報告を送ります。', 'Envia um relatório para ajudar a corrigir um problema.', 'Invia una segnalazione per aiutare a risolvere un problema.'),
    'Show advanced settings': ('Mostrar ajustes avanzados', '詳細設定を表示', 'Mostrar configurações avançadas', 'Mostra impostazioni avanzate'),
    'Shows the disc drive on Home.': ('Muestra la unidad de disco en Inicio.', 'ホームにディスクドライブを表示します。', 'Mostra o leitor de disco no Início.', "Mostra l'unità disco nella Home."),
    'Shows the edges of the next and previous pages.': ('Muestra los bordes de la página anterior y la siguiente.', '前と次のページの端を表示します。', 'Mostra as bordas da página anterior e da próxima.', 'Mostra i bordi della pagina precedente e successiva.'),
    "Shows the game's disc on its page.": ('Muestra el disco del juego en su página.', 'ゲームのページにディスクを表示します。', 'Mostra o disco do jogo na página dele.', 'Mostra il disco del gioco nella sua pagina.'),
    'Shows the games you hid from Home.': ('Muestra los juegos que ocultaste de Inicio.', 'ホームから隠したゲームを表示します。', 'Mostra os jogos que você escondeu do Início.', 'Mostra i giochi che hai nascosto dalla Home.'),
    'Shows your RiiTag.': ('Muestra tu RiiTag.', 'あなたのRiiTagを表示します。', 'Mostra seu RiiTag.', 'Mostra il tuo RiiTag.'),
    'Shrinks the menu if your TV cuts off its edges.': ('Reduce el menú si tu TV corta los bordes.', 'テレビで端が切れるときにメニューを小さくします。', 'Diminui o menu se sua TV corta as bordas.', 'Rimpicciolisce il menu se la TV ne taglia i bordi.'),
    'Smaller tiles with more room between them.': ('Fichas más pequeñas con más espacio entre ellas.', 'タイルを小さくして間隔を広げます。', 'Blocos menores com mais espaço entre eles.', 'Riquadri più piccoli con più spazio tra loro.'),
    'Softens the picture to hide flicker.': ('Suaviza la imagen para ocultar el parpadeo.', '画面を柔らかくしてちらつきを隠します。', 'Suaviza a imagem para esconder a cintilação.', "Ammorbidisce l'immagine per nascondere lo sfarfallio."),
    'Some USB partitions could not be read.': ('Algunas particiones USB no se pudieron leer.', '読み込めなかったUSBのパーティションがあります。', 'Algumas partições USB não puderam ser lidas.', 'Alcune partizioni USB non sono state lette.'),
    'Start RiftWii from the Wii Menu.': ('Inicia RiftWii desde el Menú Wii.', 'WiiメニューからRiftWiiを起動します。', 'Inicie o RiftWii pelo Menu Wii.', 'Avvia RiftWii dal Menu Wii.'),
    'Starts games with the WiiRD debugger.': ('Inicia los juegos con el depurador WiiRD.', 'WiiRDデバッガーでゲームを起動します。', 'Inicia os jogos com o depurador WiiRD.', 'Avvia i giochi con il debugger WiiRD.'),
    'Starts your last game after a short countdown.': ('Inicia tu último juego tras una breve cuenta atrás.', '短いカウントダウンの後、最後に遊んだゲームを起動します。', 'Inicia seu último jogo após uma breve contagem.', 'Avvia il tuo ultimo gioco dopo un breve conto alla rovescia.'),
    'Take pictures while you play.': ('Haz capturas mientras juegas.', '遊びながら画面を撮影します。', 'Tire fotos enquanto joga.', 'Scatta foto mentre giochi.'),
    'Test switches are turning parts of RiftWii off.': ('Hay interruptores de prueba desactivando partes de RiftWii.', 'テスト用スイッチがRiftWiiの一部をオフにしています。', 'Chaves de teste estão desligando partes do RiftWii.', 'Degli interruttori di prova stanno spegnendo parti di RiftWii.'),
    'The TV signal games use: 60 Hz, 50 Hz, 480p or 240p.': ('La señal de TV que usan los juegos: 60 Hz, 50 Hz, 480p o 240p.', 'ゲームのテレビ信号：60Hz、50Hz、480p、240p。', 'O sinal de TV dos jogos: 60 Hz, 50 Hz, 480p ou 240p.', 'Il segnale TV dei giochi: 60 Hz, 50 Hz, 480p o 240p.'),
    'The language games are told to use.': ('El idioma que se indica a los juegos.', 'ゲームに伝える言語です。', 'O idioma que os jogos devem usar.', 'La lingua che viene indicata ai giochi.'),
    'The language the menu is written in.': ('El idioma en que está escrito el menú.', 'メニューの言語です。', 'O idioma em que o menu está escrito.', 'La lingua in cui è scritto il menu.'),
    'The letters the menu is written in.': ('Las letras con que está escrito el menú.', 'メニューの文字の書体です。', 'As letras em que o menu está escrito.', 'I caratteri con cui è scritto il menu.'),
    "The menu's colors, pictures and sounds.": ('Los colores, imágenes y sonidos del menú.', 'メニューの色、画像、音です。', 'As cores, imagens e sons do menu.', 'I colori, le immagini e i suoni del menu.'),
    "The online service that replaces Nintendo's.": ('El servicio en línea que reemplaza al de Nintendo.', '任天堂の代わりのオンラインサービスです。', 'O serviço online que substitui o da Nintendo.', 'Il servizio online che sostituisce quello di Nintendo.'),
    'The order games are listed in.': ('El orden en que aparecen los juegos.', 'ゲームの並び順です。', 'A ordem em que os jogos aparecem.', "L'ordine in cui sono elencati i giochi."),
    'The system software games run under.': ('El software del sistema con el que se ejecutan los juegos.', 'ゲームを動かすシステムソフトです。', 'O software do sistema em que os jogos rodam.', 'Il software di sistema con cui girano i giochi.'),
    'The system software the menu runs under.': ('El software del sistema con el que se ejecuta el menú.', 'メニューを動かすシステムソフトです。', 'O software do sistema em que o menu roda.', 'Il software di sistema con cui gira il menu.'),
    'Use USB controllers, keyboards and mice.': ('Usa mandos, teclados y ratones USB.', 'USBのコントローラー、キーボード、マウスを使います。', 'Use controles, teclados e mouses USB.', 'Usa controller, tastiere e mouse USB.'),
    "Uses this Wii's own menu music.": ('Usa la música del menú de esta Wii.', 'このWiiのメニューの音楽を使います。', 'Usa a música do menu deste Wii.', 'Usa la musica del menu di questa Wii.'),
    "Uses this Wii's own menu sounds.": ('Usa los sonidos del menú de esta Wii.', 'このWiiのメニューの効果音を使います。', 'Usa os sons do menu deste Wii.', 'Usa i suoni del menu di questa Wii.'),
    'What changed in this version.': ('Qué cambió en esta versión.', 'このバージョンで変わった点です。', 'O que mudou nesta versão.', 'Cosa è cambiato in questa versione.'),
    "What the copy of the Wii's memory keeps.": ('Qué guarda la copia de la memoria de la Wii.', 'Wiiのメモリーのコピーに残すものです。', 'O que a cópia da memória do Wii guarda.', 'Cosa tiene la copia della memoria della Wii.'),
    'What you see while a game starts.': ('Lo que ves mientras arranca un juego.', 'ゲームの起動中に表示されるものです。', 'O que você vê enquanto um jogo inicia.', 'Cosa vedi mentre parte un gioco.'),
    'Where Wii games keep their saves.': ('Dónde guardan sus partidas los juegos de Wii.', 'Wiiのゲームのセーブの保存先です。', 'Onde os jogos de Wii guardam os saves.', 'Dove i giochi Wii tengono i salvataggi.'),
    'Where you go when you quit a game.': ('Adónde vas al salir de un juego.', 'ゲームをやめたときの行き先です。', 'Para onde você vai ao sair de um jogo.', 'Dove vai quando esci da un gioco.'),
    'Whether games are looked for on the SD card.': ('Si se buscan juegos en la tarjeta SD.', 'SDカードでゲームを探すかどうかです。', 'Se os jogos são procurados no cartão SD.', 'Se cercare i giochi sulla scheda SD.'),
    'Which buttons take you out of a game.': ('Qué botones te sacan de un juego.', 'ゲームから抜けるボタンです。', 'Quais botões tiram você de um jogo.', 'Quali pulsanti ti fanno uscire da un gioco.'),
    "Which drive holds the copy of the Wii's memory.": ('Qué unidad guarda la copia de la memoria de la Wii.', 'Wiiのメモリーのコピーを置くドライブです。', 'Qual drive guarda a cópia da memória do Wii.', 'Quale unità tiene la copia della memoria della Wii.'),
    'Which games Home shows.': ('Qué juegos muestra Inicio.', 'ホームに表示するゲームです。', 'Quais jogos o Início mostra.', 'Quali giochi mostra la Home.'),
    'Which memory card GameCube games use.': ('Qué tarjeta de memoria usan los juegos de GameCube.', 'ゲームキューブのゲームが使うメモリーカードです。', 'Qual cartão de memória os jogos de GameCube usam.', 'Quale memory card usano i giochi GameCube.'),
    'Which page Home opens on.': ('En qué página se abre Inicio.', 'ホームを開いたときのページです。', 'Em qual página o Início abre.', 'Su quale pagina si apre la Home.'),
    'Which song the menu plays.': ('Qué canción suena en el menú.', 'メニューで流す曲です。', 'Qual música o menu toca.', 'Quale brano suona il menu.'),
    "Who made RiftWii's parts, and its license.": ('Quién hizo las partes de RiftWii y su licencia.', 'RiftWiiの各部分の作者とライセンスです。', 'Quem fez as partes do RiftWii e sua licença.', 'Chi ha creato le parti di RiftWii e la sua licenza.'),
    'Your SteamGridDB key.': ('Tu clave de SteamGridDB.', 'あなたのSteamGridDBのキーです。', 'Sua chave do SteamGridDB.', 'La tua chiave SteamGridDB.'),
})
KO.update({
    '1 setting': '설정 1개',
    '{1} settings': '설정 {1}개',
    '12-hour or 24-hour time.': '12시간 또는 24시간 표시.',
    'A short tour of RiftWii.': 'RiftWii를 간단히 둘러봅니다.',
    'A white box behind channel banners.': '채널 배너 뒤에 흰색 상자를 둡니다.',
    'Blinks the disc slot while a game loads.': '게임을 불러오는 동안 디스크 슬롯이 깜박입니다.',
    'Checks that the Wii is online.': 'Wii가 온라인인지 확인합니다.',
    'Copies GameCube saves before each game starts.': '게임을 시작하기 전에 게임큐브 세이브를 복사합니다.',
    'Copies a Wii disc to your USB drive or SD card.': 'Wii 디스크를 USB 드라이브나 SD 카드로 복사합니다.',
    'Copies network packs again on the next launch.': '다음 실행 때 네트워크 팩을 다시 복사합니다.',
    'Copy controller layouts from Nintendont.': 'Nintendont의 컨트롤러 배치를 복사합니다.',
    'Copy your saves over from Nintendont.': 'Nintendont의 세이브를 가져옵니다.',
    'Counts the games you play, for Recently played.': '플레이한 게임을 셉니다(최근 플레이용).',
    'Default options for installed emulators.': '설치된 에뮬레이터의 기본 옵션입니다.',
    'Download themes made by the community.': '커뮤니티가 만든 테마를 내려받습니다.',
    "Downloads covers Home doesn't have yet.": '홈에 아직 없는 커버를 내려받습니다.',
    'Downloads covers for emulator games.': '에뮬레이터 게임의 커버를 내려받습니다.',
    'Downloads the newest game names.': '최신 게임 이름을 내려받습니다.',
    'Draws the menu for a 4:3 or a 16:9 TV.': '4:3 또는 16:9 TV에 맞게 메뉴를 그립니다.',
    'Extra covers from SteamGridDB.': 'SteamGridDB의 추가 커버입니다.',
    'Finds mod packs shared from a PC.': 'PC에서 공유한 모드 팩을 찾습니다.',
    'Fix worn sticks and triggers.': '닳은 스틱과 트리거를 보정합니다.',
    'GameCube controllers through a USB adapter.': 'USB 어댑터로 연결한 게임큐브 컨트롤러입니다.',
    'How games look on Home.': '홈에서 게임이 보이는 모습입니다.',
    "How loud the menu's clicks are.": '메뉴 클릭 소리의 크기입니다.',
    "How round the Channels view's tiles are.": '채널 보기 타일의 모서리 둥글기입니다.',
    'How to set up a USB drive.': 'USB 드라이브를 준비하는 방법입니다.',
    "How wide the game's picture is drawn.": '게임 화면을 그리는 너비입니다.',
    'Install WADs, or copy saves and Miis.': 'WAD를 설치하거나 세이브와 Mii를 복사합니다.',
    'Keeps the music playing while a game starts.': '게임이 시작되는 동안 음악을 계속 재생합니다.',
    'Lets GameCube controllers rumble.': '게임큐브 컨트롤러가 진동하게 합니다.',
    'Lets RiftWii download names, covers and updates.': 'RiftWii가 이름, 커버, 업데이트를 내려받게 합니다.',
    'Lets Wii Remotes rumble.': 'Wii 리모컨이 진동하게 합니다.',
    "Lists the Wii's own channels on Home too.": 'Wii 자체 채널도 홈에 표시합니다.',
    'Lock games by age rating with a PIN.': '연령 등급별로 게임을 PIN으로 잠급니다.',
    'Makes games use 4:3 or widescreen.': '게임을 4:3 또는 와이드로 표시하게 합니다.',
    'More folders to look for games in.': '게임을 찾을 추가 폴더입니다.',
    'No d2x cIOS was found.': 'd2x cIOS를 찾지 못했습니다.',
    'No settings match "{1}".': '"{1}"에 맞는 설정이 없습니다.',
    "Plays a game's banner music on its page.": '게임 페이지에서 배너 음악을 재생합니다.',
    'Plays music while the menu is open.': '메뉴가 열려 있는 동안 음악을 재생합니다.',
    'Puts every setting back as it came.': '모든 설정을 처음 상태로 되돌립니다.',
    'Reads your drives again.': '드라이브를 다시 읽습니다.',
    "Removes black bars at the picture's edges.": '화면 가장자리의 검은 띠를 없앱니다.',
    'Removes your SteamGridDB key.': 'SteamGridDB 키를 지웁니다.',
    'Search settings': '설정 검색',
    'See what your USB controllers are pressing.': 'USB 컨트롤러가 누르는 버튼을 봅니다.',
    "Sends RiftWii's log to a USB Gecko.": 'RiftWii의 로그를 USB Gecko로 보냅니다.',
    'Sends a report to help fix a problem.': '문제 해결을 돕는 보고서를 보냅니다.',
    'Show advanced settings': '고급 설정 표시',
    'Shows the disc drive on Home.': '홈에 디스크 드라이브를 표시합니다.',
    'Shows the edges of the next and previous pages.': '이전 페이지와 다음 페이지의 가장자리를 보여 줍니다.',
    "Shows the game's disc on its page.": '게임 페이지에 디스크를 보여 줍니다.',
    'Shows the games you hid from Home.': '홈에서 숨긴 게임을 보여 줍니다.',
    'Shows your RiiTag.': '내 RiiTag를 보여 줍니다.',
    'Shrinks the menu if your TV cuts off its edges.': 'TV가 가장자리를 자르면 메뉴를 줄입니다.',
    'Smaller tiles with more room between them.': '타일을 작게 하고 간격을 넓힙니다.',
    'Softens the picture to hide flicker.': '화면을 부드럽게 해 깜박임을 줄입니다.',
    'Some USB partitions could not be read.': '일부 USB 파티션을 읽지 못했습니다.',
    'Start RiftWii from the Wii Menu.': 'Wii 메뉴에서 RiftWii를 시작합니다.',
    'Starts games with the WiiRD debugger.': 'WiiRD 디버거로 게임을 시작합니다.',
    'Starts your last game after a short countdown.': '짧은 카운트다운 뒤 마지막 게임을 시작합니다.',
    'Take pictures while you play.': '플레이 중에 스크린샷을 찍습니다.',
    'Test switches are turning parts of RiftWii off.': '테스트 스위치가 RiftWii 일부를 끄고 있습니다.',
    'The TV signal games use: 60 Hz, 50 Hz, 480p or 240p.': '게임의 TV 신호: 60Hz, 50Hz, 480p, 240p.',
    'The language games are told to use.': '게임에 알려 주는 언어입니다.',
    'The language the menu is written in.': '메뉴에 쓰이는 언어입니다.',
    'The letters the menu is written in.': '메뉴에 쓰이는 글꼴입니다.',
    "The menu's colors, pictures and sounds.": '메뉴의 색, 그림, 소리입니다.',
    "The online service that replaces Nintendo's.": '닌텐도 서비스를 대신하는 온라인 서비스입니다.',
    'The order games are listed in.': '게임이 나열되는 순서입니다.',
    'The system software games run under.': '게임을 실행하는 시스템 소프트웨어입니다.',
    'The system software the menu runs under.': '메뉴를 실행하는 시스템 소프트웨어입니다.',
    'Use USB controllers, keyboards and mice.': 'USB 컨트롤러, 키보드, 마우스를 사용합니다.',
    "Uses this Wii's own menu music.": '이 Wii의 메뉴 음악을 사용합니다.',
    "Uses this Wii's own menu sounds.": '이 Wii의 메뉴 효과음을 사용합니다.',
    'What changed in this version.': '이 버전에서 바뀐 점입니다.',
    "What the copy of the Wii's memory keeps.": 'Wii 메모리 사본에 보관할 내용입니다.',
    'What you see while a game starts.': '게임이 시작되는 동안 보이는 화면입니다.',
    'Where Wii games keep their saves.': 'Wii 게임의 세이브를 보관하는 곳입니다.',
    'Where you go when you quit a game.': '게임을 그만두었을 때 가는 곳입니다.',
    'Whether games are looked for on the SD card.': 'SD 카드에서 게임을 찾을지 정합니다.',
    'Which buttons take you out of a game.': '게임에서 나가는 버튼입니다.',
    "Which drive holds the copy of the Wii's memory.": 'Wii 메모리 사본을 두는 드라이브입니다.',
    'Which games Home shows.': '홈에 보이는 게임입니다.',
    'Which memory card GameCube games use.': '게임큐브 게임이 쓰는 메모리 카드입니다.',
    'Which page Home opens on.': '홈이 열리는 페이지입니다.',
    'Which song the menu plays.': '메뉴에서 재생할 곡입니다.',
    "Who made RiftWii's parts, and its license.": 'RiftWii 구성 요소의 제작자와 라이선스입니다.',
    'Your SteamGridDB key.': '내 SteamGridDB 키입니다.',
})
FR.update({
    '1 setting': '1 réglage',
    '{1} settings': '{1} réglages',
    '12-hour or 24-hour time.': 'Heure sur 12 ou 24 heures.',
    'A short tour of RiftWii.': 'Une courte visite de RiftWii.',
    'A white box behind channel banners.': 'Un cadre blanc derrière les bannières des chaînes.',
    'Blinks the disc slot while a game loads.': "La fente du disque clignote pendant le chargement d'un jeu.",
    'Checks that the Wii is online.': 'Vérifie que la Wii est en ligne.',
    'Copies GameCube saves before each game starts.': 'Copie les sauvegardes GameCube avant chaque partie.',
    'Copies a Wii disc to your USB drive or SD card.': 'Copie un disque Wii sur votre clé USB ou carte SD.',
    'Copies network packs again on the next launch.': 'Recopie les packs réseau au prochain lancement.',
    'Copy controller layouts from Nintendont.': 'Copiez les configurations de manettes de Nintendont.',
    'Copy your saves over from Nintendont.': 'Récupérez vos sauvegardes de Nintendont.',
    'Counts the games you play, for Recently played.': 'Compte les jeux joués, pour Joués récemment.',
    'Default options for installed emulators.': 'Options par défaut des émulateurs installés.',
    'Download themes made by the community.': 'Téléchargez des thèmes faits par la communauté.',
    "Downloads covers Home doesn't have yet.": "Télécharge les jaquettes qui manquent à l'Accueil.",
    'Downloads covers for emulator games.': "Télécharge les jaquettes des jeux d'émulateurs.",
    'Downloads the newest game names.': 'Télécharge les noms de jeux les plus récents.',
    'Draws the menu for a 4:3 or a 16:9 TV.': 'Affiche le menu pour une télé 4:3 ou 16:9.',
    'Extra covers from SteamGridDB.': 'Jaquettes en plus depuis SteamGridDB.',
    'Finds mod packs shared from a PC.': 'Trouve les packs de mods partagés depuis un PC.',
    'Fix worn sticks and triggers.': 'Corrigez les sticks et gâchettes usés.',
    'GameCube controllers through a USB adapter.': 'Manettes GameCube via un adaptateur USB.',
    'How games look on Home.': "L'apparence des jeux à l'Accueil.",
    "How loud the menu's clicks are.": 'Le volume des clics du menu.',
    "How round the Channels view's tiles are.": "L'arrondi des tuiles de la vue Chaînes.",
    'How to set up a USB drive.': 'Comment préparer une clé USB.',
    "How wide the game's picture is drawn.": "La largeur de l'image du jeu.",
    'Install WADs, or copy saves and Miis.': 'Installez des WAD ou copiez sauvegardes et Mii.',
    'Keeps the music playing while a game starts.': "Garde la musique pendant le lancement d'un jeu.",
    'Lets GameCube controllers rumble.': 'Permet aux manettes GameCube de vibrer.',
    'Lets RiftWii download names, covers and updates.': 'Permet à RiftWii de télécharger noms, jaquettes et mises à jour.',
    'Lets Wii Remotes rumble.': 'Permet aux Wiimotes de vibrer.',
    "Lists the Wii's own channels on Home too.": "Affiche aussi les chaînes de la Wii à l'Accueil.",
    'Lock games by age rating with a PIN.': 'Verrouillez les jeux par âge avec un code.',
    'Makes games use 4:3 or widescreen.': 'Fait passer les jeux en 4:3 ou en large.',
    'More folders to look for games in.': "D'autres dossiers où chercher des jeux.",
    'No d2x cIOS was found.': 'Aucun cIOS d2x trouvé.',
    'No settings match "{1}".': 'Aucun réglage ne correspond à « {1} ».',
    "Plays a game's banner music on its page.": "Joue la musique de la bannière d'un jeu sur sa page.",
    'Plays music while the menu is open.': 'Joue de la musique pendant que le menu est ouvert.',
    'Puts every setting back as it came.': "Remet tous les réglages d'origine.",
    'Reads your drives again.': 'Relit vos supports.',
    "Removes black bars at the picture's edges.": "Retire les bandes noires sur les bords de l'image.",
    'Removes your SteamGridDB key.': 'Supprime votre clé SteamGridDB.',
    'Search settings': 'Chercher un réglage',
    'See what your USB controllers are pressing.': 'Voyez ce que pressent vos manettes USB.',
    "Sends RiftWii's log to a USB Gecko.": 'Envoie le journal de RiftWii à un USB Gecko.',
    'Sends a report to help fix a problem.': 'Envoie un rapport pour aider à corriger un problème.',
    'Show advanced settings': 'Afficher les réglages avancés',
    'Shows the disc drive on Home.': "Affiche le lecteur de disque à l'Accueil.",
    'Shows the edges of the next and previous pages.': 'Affiche les bords des pages précédente et suivante.',
    "Shows the game's disc on its page.": 'Affiche le disque du jeu sur sa page.',
    'Shows the games you hid from Home.': "Affiche les jeux masqués de l'Accueil.",
    'Shows your RiiTag.': 'Affiche votre RiiTag.',
    'Shrinks the menu if your TV cuts off its edges.': 'Réduit le menu si votre télé en coupe les bords.',
    'Smaller tiles with more room between them.': 'Des tuiles plus petites, plus espacées.',
    'Softens the picture to hide flicker.': "Adoucit l'image pour cacher le scintillement.",
    'Some USB partitions could not be read.': "Certaines partitions USB n'ont pas pu être lues.",
    'Start RiftWii from the Wii Menu.': 'Lancez RiftWii depuis le Menu Wii.',
    'Starts games with the WiiRD debugger.': 'Lance les jeux avec le débogueur WiiRD.',
    'Starts your last game after a short countdown.': 'Lance votre dernier jeu après un court compte à rebours.',
    'Take pictures while you play.': 'Prenez des captures pendant que vous jouez.',
    'Test switches are turning parts of RiftWii off.': 'Des réglages de test désactivent une partie de RiftWii.',
    'The TV signal games use: 60 Hz, 50 Hz, 480p or 240p.': 'Le signal télé des jeux : 60 Hz, 50 Hz, 480p ou 240p.',
    'The language games are told to use.': 'La langue indiquée aux jeux.',
    'The language the menu is written in.': 'La langue du menu.',
    'The letters the menu is written in.': 'La police du menu.',
    "The menu's colors, pictures and sounds.": 'Les couleurs, images et sons du menu.',
    "The online service that replaces Nintendo's.": 'Le service en ligne qui remplace celui de Nintendo.',
    'The order games are listed in.': "L'ordre des jeux.",
    'The system software games run under.': 'Le logiciel système des jeux.',
    'The system software the menu runs under.': 'Le logiciel système du menu.',
    'Use USB controllers, keyboards and mice.': 'Utilisez manettes, claviers et souris USB.',
    "Uses this Wii's own menu music.": 'Utilise la musique du menu de cette Wii.',
    "Uses this Wii's own menu sounds.": 'Utilise les sons du menu de cette Wii.',
    'What changed in this version.': 'Ce qui a changé dans cette version.',
    "What the copy of the Wii's memory keeps.": 'Ce que garde la copie de la mémoire de la Wii.',
    'What you see while a game starts.': "Ce que vous voyez au lancement d'un jeu.",
    'Where Wii games keep their saves.': 'Où les jeux Wii gardent leurs sauvegardes.',
    'Where you go when you quit a game.': 'Où vous allez en quittant un jeu.',
    'Whether games are looked for on the SD card.': 'Chercher ou non des jeux sur la carte SD.',
    'Which buttons take you out of a game.': 'Les boutons pour quitter un jeu.',
    "Which drive holds the copy of the Wii's memory.": 'Le support qui garde la copie de la mémoire de la Wii.',
    'Which games Home shows.': "Les jeux affichés à l'Accueil.",
    'Which memory card GameCube games use.': 'La carte mémoire des jeux GameCube.',
    'Which page Home opens on.': "La page où s'ouvre l'Accueil.",
    'Which song the menu plays.': 'Le morceau joué par le menu.',
    "Who made RiftWii's parts, and its license.": 'Les auteurs des parties de RiftWii et sa licence.',
    'Your SteamGridDB key.': 'Votre clé SteamGridDB.',
})


# The game's own Settings page, made like Settings' pages.
T.update({
})
KO.update({
})
FR.update({
})

# What's new in this release.
T.update({
    "The menu no longer runs out of memory in long sessions": ("El menú ya no se queda sin memoria en sesiones largas", "長く使ってもメニューのメモリが足りなくならない", "O menu não fica mais sem memória em sessões longas", "Il menu non resta più senza memoria nelle sessioni lunghe"),
    "Screens give their memory back when you leave them": ("Las pantallas liberan su memoria al salir de ellas", "画面を閉じるとメモリを返すように", "As telas liberam a memória quando você sai delas", "Le schermate liberano la memoria quando le chiudi"),
    "On Default, USB controllers play as Classic Controllers": ("En Predeterminado, los mandos USB son Mandos Clásicos", "標準ではUSBコントローラがクラシックコントローラに", "No Padrão, controles USB jogam como Classic Controller", "Su Predefinito i controller USB fanno da tradizionali"),
    "Screenshots from GameCube and USB controllers in Wii games": ("Capturas con mandos de GameCube y USB en juegos de Wii", "Wiiのゲームでゲームキューブ・USBコントローラから画面写真", "Capturas com controles de GameCube e USB em jogos de Wii", "Screenshot dai controller GameCube e USB nei giochi Wii"),
    "Wii U Pro Controller fix for Pro Evolution Soccer 2013": ("Mando Pro de Wii U arreglado en Pro Evolution Soccer 2013", "ウイニングイレブン2013でWii U PROコントローラを修正", "Controle Pro do Wii U corrigido no Pro Evolution Soccer 2013", "Wii U Pro Controller corretto in Pro Evolution Soccer 2013"),
    "Bookshelf boxes stay put with other loaders' covers": ("Bookshelf ya no cambia sus cajas por portadas ajenas", "他のローダーのパッケージがあってもBookshelfの箱が変わらない", "Caixas do Bookshelf ficam com capas de outros loaders", "Bookshelf tiene le scatole con copertine di altri loader"),
})
KO.update({
    "The menu no longer runs out of memory in long sessions": "오래 써도 메뉴의 메모리가 부족해지지 않음",
    "Screens give their memory back when you leave them": "화면을 닫으면 메모리를 돌려줌",
    "On Default, USB controllers play as Classic Controllers": "기본에서 USB 컨트롤러가 클래식 컨트롤러로 작동",
    "Screenshots from GameCube and USB controllers in Wii games": "Wii 게임에서 게임큐브·USB 컨트롤러로 스크린샷",
    "Wii U Pro Controller fix for Pro Evolution Soccer 2013": "위닝일레븐 2013에서 Wii U 프로 컨트롤러 수정",
    "Bookshelf boxes stay put with other loaders' covers": "다른 로더의 커버가 있어도 Bookshelf 케이스 유지",
})
FR.update({
    "The menu no longer runs out of memory in long sessions": "Le menu ne manque plus de mémoire à la longue",
    "Screens give their memory back when you leave them": "Les écrans libèrent leur mémoire quand on les quitte",
    "On Default, USB controllers play as Classic Controllers": "Par défaut, les manettes USB sont des Manettes Classiques",
    "Screenshots from GameCube and USB controllers in Wii games": "Captures depuis manettes GameCube et USB dans les jeux Wii",
    "Wii U Pro Controller fix for Pro Evolution Soccer 2013": "Manette Pro Wii U corrigée pour Pro Evolution Soccer 2013",
    "Bookshelf boxes stay put with other loaders' covers": "Bookshelf garde ses boîtes avec les jaquettes d'autres",
})

T.update({
    "RVZ note before a game starts": (
        "Aviso de RVZ antes de empezar un juego",
        "ゲーム開始前のRVZの注意",
        "Aviso de RVZ antes de iniciar um jogo",
        "Avviso RVZ prima di avviare un gioco"),
    "Show again": ("Mostrar de nuevo", "再び表示する", "Mostrar de novo", "Mostra di nuovo"),
    "Don't show again turned off the RVZ note before a game starts.": (
        "No volver a mostrar desactivó el aviso de RVZ antes de empezar un juego.",
        "「今後表示しない」で、ゲーム開始前のRVZの注意を非表示にしました。",
        "Não mostrar de novo desativou o aviso de RVZ antes de iniciar um jogo.",
        "Non mostrare più ha disattivato l'avviso RVZ prima dell'avvio di un gioco."),
    "You turned off the \"RVZ is experimental\" note that comes before an RVZ game starts. Show again brings it back. Warnings about a particular game stay on.": (
        "Desactivaste el aviso «RVZ es experimental» que aparece antes de empezar un juego RVZ. Mostrar de nuevo lo vuelve a activar. Los avisos de un juego concreto siguen activos.",
        "RVZゲームの開始前に出る「RVZは実験的」の注意を非表示にしています。「再び表示する」で元に戻ります。特定のゲームに関する警告は表示されたままです。",
        "Você desativou o aviso \"RVZ é experimental\" que aparece antes de iniciar um jogo RVZ. Mostrar de novo o traz de volta. Os avisos de um jogo específico continuam ativos.",
        "Hai disattivato l'avviso \"RVZ è sperimentale\" che compare prima dell'avvio di un gioco RVZ. Mostra di nuovo lo riattiva. Gli avvisi su un gioco specifico restano attivi."),
    "The RVZ note comes before RVZ games again.": (
        "El aviso de RVZ vuelve a aparecer antes de los juegos RVZ.",
        "RVZゲームの前にRVZの注意が再び表示されます。",
        "O aviso de RVZ volta a aparecer antes dos jogos RVZ.",
        "L'avviso RVZ torna a comparire prima dei giochi RVZ."),
})
MORE["ko"].update({
    "RVZ note before a game starts": "게임 시작 전 RVZ 안내",
    "Show again": "다시 표시",
    "Don't show again turned off the RVZ note before a game starts.": "'다시 표시 안 함'으로 게임 시작 전 RVZ 안내를 껐습니다.",
    "You turned off the \"RVZ is experimental\" note that comes before an RVZ game starts. Show again brings it back. Warnings about a particular game stay on.": "RVZ 게임을 시작하기 전의 \"RVZ는 실험적입니다\" 안내를 껐습니다. '다시 표시'를 누르면 다시 나타납니다. 특정 게임에 대한 경고는 그대로 표시됩니다.",
    "The RVZ note comes before RVZ games again.": "이제 RVZ 게임 전에 RVZ 안내가 다시 표시됩니다.",
})
MORE["fr"].update({
    "RVZ note before a game starts": "Avis RVZ avant le début d'un jeu",
    "Show again": "Réafficher",
    "Don't show again turned off the RVZ note before a game starts.": "Ne plus afficher a désactivé l'avis RVZ avant le début d'un jeu.",
    "You turned off the \"RVZ is experimental\" note that comes before an RVZ game starts. Show again brings it back. Warnings about a particular game stay on.": "Vous avez désactivé l'avis « RVZ est expérimental » qui précède un jeu RVZ. Réafficher le rétablit. Les avertissements propres à un jeu restent actifs.",
    "The RVZ note comes before RVZ games again.": "L'avis RVZ précède de nouveau les jeux RVZ.",
})

def escape(s):
    return s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")


T.update({
    "Channel background": ('Fondo de los canales', 'チャンネルの背景', 'Fundo dos canais', 'Sfondo dei canali'),
    "White": ('Blanco', '白', 'Branco', 'Bianco'),
    "Transparent": ('Transparente', '透明', 'Transparente', 'Trasparente'),
    "Show non-game channels": ('Mostrar canales que no son juegos', 'ゲーム以外のチャンネルを表示', 'Mostrar canais que não são jogos', 'Mostra i canali non di gioco'),
    "Nintendo's own channels are listed on Home now.": ('Los canales de Nintendo ya se listan en el inicio.', '任天堂のチャンネルをホームに表示するようにしました。', 'Os canais da Nintendo já aparecem no início.', 'I canali Nintendo ora sono nella home.'),
    "Only games are listed on Home now.": ('Ahora solo se listan juegos en el inicio.', 'ホームにはゲームだけを表示するようにしました。', 'Agora só jogos aparecem no início.', 'Ora nella home sono elencati solo i giochi.'),
    "Boot from": ('Iniciar desde', '起動元', 'Iniciar de', 'Avvia da'),
    "Boot": ('Iniciar', '起動', 'Iniciar', 'Avvia'),
    "Real NAND": ('NAND real', '実NAND', 'NAND real', 'NAND reale'),
    "Emulated NAND": ('NAND emulada', 'エミュレートNAND', 'NAND emulada', 'NAND emulata'),
    "Game IOS": ('IOS del juego', 'ゲームのIOS', 'IOS do jogo', 'IOS del gioco'),
    "The IOS RiftWii starts the channel under.": ('El IOS con el que RiftWii inicia el canal.', 'RiftWiiがこのチャンネルを起動するIOSです。', 'O IOS com que o RiftWii inicia o canal.', "L'IOS con cui RiftWii avvia il canale."),
    "Emulated NAND (not here)": ('NAND emulada (no aquí)', 'エミュレートNAND (ここにはありません)', 'NAND emulada (não aqui)', 'NAND emulata (non qui)'),
    "Real NAND (not here)": ('NAND real (no aquí)', '実NAND (ここにはありません)', 'NAND real (não aqui)', 'NAND reale (non qui)'),
    "The Wii has no copy of this game that can start. Pick the emulated NAND, or install the game there.": ('La Wii no tiene ninguna copia de este juego que pueda iniciarse. Elige la NAND emulada o instala el juego ahí.', 'Wii本体には起動できるこのゲームのコピーがありません。エミュレートNANDを選ぶか、そこにゲームをインストールしてください。', 'O Wii não tem nenhuma cópia deste jogo que possa iniciar. Escolha a NAND emulada ou instale o jogo lá.', 'La Wii non ha una copia di questo gioco che possa avviarsi. Scegli la NAND emulata o installa il gioco lì.'),
    "Starts like the Wii Menu, with saves on the Wii. Game IOS, cheats and RiftWii loader extras do not apply.": ("Inicia como el Menú de Wii, con partidas en la Wii. No aplica IOS del juego, trucos ni extras del cargador.", "Wiiメニューと同じように起動し、セーブはWii本体に残ります。ゲームIOS、チート、RiftWiiの追加機能は使いません。", "Inicia como o Menu Wii, com saves no Wii. IOS do jogo, trapaças e extras do carregador não se aplicam.", "Avvia come il Menu Wii, con salvataggi sulla Wii. IOS del gioco, trucchi ed extra del loader non si applicano."),
    "The copy RiftWii lists starts, with its own save.": ('Se inicia la copia que RiftWii muestra, con su propia partida.', 'RiftWiiが表示するコピーが、独自のセーブとともに起動します。', 'Inicia a cópia que o RiftWii lista, com o próprio save.', 'Si avvia la copia che RiftWii elenca, con il suo salvataggio.'),
    "The copy in {1} starts, and saves stay there on the SD card.": ('Se inicia la copia en {1} y las partidas se quedan ahí, en la tarjeta SD.', '{1}のコピーが起動し、セーブはSDカードのそこに残ります。', 'Inicia a cópia em {1} e os saves ficam lá, no cartão SD.', 'Si avvia la copia in {1} e i salvataggi restano lì, sulla scheda SD.'),
    "The emulated NAND's copy starts; its save is on the SD card in {1}.": ('Se inicia la copia de la NAND emulada; su partida está en la tarjeta SD, en {1}.', 'エミュレートNANDのコピーが起動します。セーブはSDカードの{1}にあります。', 'Inicia a cópia da NAND emulada; o save está no cartão SD em {1}.', 'Si avvia la copia della NAND emulata; il salvataggio è sulla scheda SD in {1}.'),
    "{1} has no copy of this game. Install it there from its WAD first.": ('{1} no tiene ninguna copia de este juego. Instálalo ahí desde su WAD primero.', '{1}にはこのゲームのコピーがありません。先にそのWADからインストールしてください。', '{1} não tem nenhuma cópia deste jogo. Instale-o lá a partir do WAD primeiro.', '{1} non ha una copia di questo gioco. Installalo lì dal suo WAD prima.'),
})
KO.update({
    "Channel background": "채널 배경",
    "White": "흰색",
    "Transparent": "투명",
    "Show non-game channels": "게임이 아닌 채널 표시",
    "Nintendo's own channels are listed on Home now.": "닌텐도 채널이 이제 홈에 표시됩니다.",
    "Only games are listed on Home now.": "이제 홈에는 게임만 표시됩니다.",
    "Boot from": "다음에서 시작",
    "Boot": "시작",
    "Real NAND": "실제 NAND",
    "Emulated NAND": "에뮬레이트 NAND",
    "Game IOS": "게임 IOS",
    "The IOS RiftWii starts the channel under.": "RiftWii가 채널을 시작하는 IOS입니다.",
    "Emulated NAND (not here)": "에뮬레이트 NAND (여기 없음)",
    "Real NAND (not here)": "실제 NAND (여기 없음)",
    "The Wii has no copy of this game that can start. Pick the emulated NAND, or install the game there.": "Wii 본체에는 시작할 수 있는 이 게임의 사본이 없습니다. 에뮬레이트 NAND를 선택하거나 거기에 게임을 설치하세요.",
    "Starts like the Wii Menu, with saves on the Wii. Game IOS, cheats and RiftWii loader extras do not apply.": "Wii 메뉴처럼 시작하며 저장은 Wii에 남습니다. 게임 IOS, 치트, RiftWii 로더 추가 기능은 적용되지 않습니다.",
    "The copy RiftWii lists starts, with its own save.": "RiftWii가 표시하는 사본이 자체 세이브와 함께 시작됩니다.",
    "The copy in {1} starts, and saves stay there on the SD card.": "{1}의 사본이 시작되고 세이브는 SD 카드의 그곳에 남습니다.",
    "The emulated NAND's copy starts; its save is on the SD card in {1}.": "에뮬레이트 NAND의 사본이 시작됩니다. 세이브는 SD 카드의 {1}에 있습니다.",
    "{1} has no copy of this game. Install it there from its WAD first.": "{1}에는 이 게임의 사본이 없습니다. 먼저 해당 WAD에서 설치하세요.",
})
FR.update({
    "Channel background": "Fond des chaînes",
    "White": "Blanc",
    "Transparent": "Transparent",
    "Show non-game channels": "Afficher les chaînes non-jeu",
    "Nintendo's own channels are listed on Home now.": "Les chaînes Nintendo sont maintenant sur l'accueil.",
    "Only games are listed on Home now.": "Seuls les jeux sont désormais listés sur l'accueil.",
    "Boot from": "Démarrer depuis",
    "Boot": "Démarrer",
    "Real NAND": "NAND réelle",
    "Emulated NAND": "NAND émulée",
    "Game IOS": "IOS du jeu",
    "The IOS RiftWii starts the channel under.": "L'IOS avec lequel RiftWii démarre la chaîne.",
    "Emulated NAND (not here)": "NAND émulée (pas ici)",
    "Real NAND (not here)": "NAND réelle (pas ici)",
    "The Wii has no copy of this game that can start. Pick the emulated NAND, or install the game there.": "La Wii n'a aucune copie de ce jeu qui puisse démarrer. Choisissez la NAND émulée, ou installez-y le jeu.",
    "Starts like the Wii Menu, with saves on the Wii. Game IOS, cheats and RiftWii loader extras do not apply.": "Démarre comme le Menu Wii, avec sauvegardes sur la Wii. IOS du jeu, codes et extras du chargeur ne s'appliquent pas.",
    "The copy RiftWii lists starts, with its own save.": "La copie que RiftWii affiche démarre, avec sa propre sauvegarde.",
    "The copy in {1} starts, and saves stay there on the SD card.": "La copie dans {1} démarre et les sauvegardes restent là, sur la carte SD.",
    "The emulated NAND's copy starts; its save is on the SD card in {1}.": "La copie de la NAND émulée démarre ; sa sauvegarde est sur la carte SD dans {1}.",
    "{1} has no copy of this game. Install it there from its WAD first.": "{1} n'a aucune copie de ce jeu. Installez-le d'abord depuis son WAD.",
})


# A retained title may have neither installed program.
T.update({
    "No copy of this channel has its program data. Install it on the Wii or in the emulated NAND.": (
        "Ninguna copia de este canal tiene su programa. Instálalo en la Wii o en la NAND emulada.",
        "このチャンネルのプログラムがありません。Wii本体またはエミュレートNANDにインストールしてください。",
        "Nenhuma cópia deste canal tem o programa. Instale no Wii ou na NAND emulada.",
        "Nessuna copia di questo canale ha il programma. Installalo sulla Wii o nella NAND emulata.",
    ),
})
MORE["ko"].update({
    "No copy of this channel has its program data. Install it on the Wii or in the emulated NAND.": "이 채널의 프로그램 데이터가 없습니다. Wii 또는 에뮬레이트 NAND에 설치하세요.",
})
MORE["fr"].update({
    "No copy of this channel has its program data. Install it on the Wii or in the emulated NAND.": "Aucune copie de cette chaîne n'a son programme. Installez-la sur la Wii ou dans la NAND émulée.",
})


T.update({
    "Homebrew": ('Homebrew', 'Homebrew', 'Homebrew', 'Homebrew'),
    "1 app": ('1 app', '1個のアプリ', '1 app', '1 app'),
    "{1} apps": ('{1} apps', '{1}個のアプリ', '{1} apps', '{1} app'),
    "No homebrew matches \"{1}\". Press 1 to change the view.": ('Ningún homebrew coincide con «{1}». Pulsa 1 para cambiar la vista.', '「{1}」に一致するHomebrewはありません。1で表示を切り替えます。', 'Nenhum homebrew corresponde a "{1}". Aperte 1 para mudar a vista.', 'Nessun homebrew corrisponde a "{1}". Premi 1 per cambiare vista.'),
    "No homebrew yet: each app is a folder in sd:/apps with its boot.dol and meta.xml. Press 1 to change the view.": ('Aún no hay homebrew: cada app es una carpeta en sd:/apps con su boot.dol y meta.xml. Pulsa 1 para cambiar la vista.', 'Homebrewがまだありません。各アプリはsd:/apps内の、boot.dolとmeta.xmlが入ったフォルダです。1で表示を切り替えます。', 'Ainda não há homebrew: cada app é uma pasta em sd:/apps com seu boot.dol e meta.xml. Aperte 1 para mudar a vista.', "Non c'è ancora homebrew: ogni app è una cartella in sd:/apps con boot.dol e meta.xml. Premi 1 per cambiare vista."),
    "The apps folder (sd:/apps) could not be read. Press 1 to change the view.": ('No se pudo leer la carpeta de apps (sd:/apps). Pulsa 1 para cambiar la vista.', 'アプリのフォルダ（sd:/apps）を読めませんでした。1で表示を切り替えます。', 'A pasta de apps (sd:/apps) não pôde ser lida. Aperte 1 para mudar a vista.', 'Impossibile leggere la cartella delle app (sd:/apps). Premi 1 per cambiare vista.'),
    "It cannot start: {1}.": ('No puede iniciarse: {1}.', '起動できません: {1}。', 'Não pode ser iniciado: {1}.', 'Non può avviarsi: {1}.'),
    "The app will start when ready.": ('La app se iniciará cuando esté lista.', 'アプリは準備ができると起動します。', 'O app inicia quando estiver pronto.', "L'app si avvierà quando è pronta."),
    "Start {1}?": ('¿Iniciar {1}?', '{1}を起動しますか?', 'Iniciar {1}?', 'Avviare {1}?'),
    "Would you like to start {1} ({2}) by {3}?": ('¿Quieres iniciar {1} ({2}) de {3}?', '{3}の{1} ({2})を起動しますか?', 'Quer iniciar {1} ({2}) de {3}?', 'Vuoi avviare {1} ({2}) di {3}?'),
    "Would you like to start {1} ({2})?": ('¿Quieres iniciar {1} ({2})?', '{1} ({2})を起動しますか?', 'Quer iniciar {1} ({2})?', 'Vuoi avviare {1} ({2})?'),
    "Would you like to start {1} by {2}?": ('¿Quieres iniciar {1} de {2}?', '{2}の{1}を起動しますか?', 'Quer iniciar {1} de {2}?', 'Vuoi avviare {1} di {2}?'),
    "Would you like to start {1}?": ('¿Quieres iniciar {1}?', '{1}を起動しますか?', 'Quer iniciar {1}?', 'Vuoi avviare {1}?'),
})
KO.update({
    "Homebrew": "홈브류",
    "1 app": "앱 1개",
    "{1} apps": "앱 {1}개",
    "No homebrew matches \"{1}\". Press 1 to change the view.": "\"{1}\"와 일치하는 홈브류가 없습니다. 보기를 바꾸려면 1번을 누르세요.",
    "No homebrew yet: each app is a folder in sd:/apps with its boot.dol and meta.xml. Press 1 to change the view.": "아직 홈브류가 없습니다. 각 앱은 boot.dol과 meta.xml이 있는 sd:/apps 안의 폴더입니다. 보기를 바꾸려면 1번을 누르세요.",
    "The apps folder (sd:/apps) could not be read. Press 1 to change the view.": "앱 폴더(sd:/apps)를 읽을 수 없습니다. 보기를 바꾸려면 1번을 누르세요.",
    "It cannot start: {1}.": "시작할 수 없습니다: {1}.",
    "The app will start when ready.": "앱은 준비되면 시작됩니다.",
    "Start {1}?": "{1}을(를) 시작할까요?",
    "Would you like to start {1} ({2}) by {3}?": "{3}의 {1} ({2})을(를) 시작할까요?",
    "Would you like to start {1} ({2})?": "{1} ({2})을(를) 시작할까요?",
    "Would you like to start {1} by {2}?": "{2}의 {1}을(를) 시작할까요?",
    "Would you like to start {1}?": "{1}을(를) 시작할까요?",
})
FR.update({
    "Homebrew": "Homebrew",
    "1 app": "1 appli",
    "{1} apps": "{1} applis",
    "No homebrew matches \"{1}\". Press 1 to change the view.": "Aucun homebrew ne correspond à « {1} ». Appuyez sur 1 pour changer de vue.",
    "No homebrew yet: each app is a folder in sd:/apps with its boot.dol and meta.xml. Press 1 to change the view.": "Pas encore d'homebrew : chaque appli est un dossier dans sd:/apps avec boot.dol et meta.xml. Appuyez sur 1 pour changer de vue.",
    "The apps folder (sd:/apps) could not be read. Press 1 to change the view.": "Le dossier des applis (sd:/apps) n'a pas pu être lu. Appuyez sur 1 pour changer de vue.",
    "It cannot start: {1}.": "Impossible de le lancer : {1}.",
    "The app will start when ready.": "L'appli démarrera lorsqu'elle sera prête.",
    "Start {1}?": "Démarrer {1} ?",
    "Would you like to start {1} ({2}) by {3}?": "Voulez-vous démarrer {1} ({2}) par {3} ?",
    "Would you like to start {1} ({2})?": "Voulez-vous démarrer {1} ({2}) ?",
    "Would you like to start {1} by {2}?": "Voulez-vous démarrer {1} par {2} ?",
    "Would you like to start {1}?": "Voulez-vous démarrer {1} ?",
})


# Homebrew launch limitations and navigation.
T.update({
    "this app's program is a boot.elf, and RiftWii starts boot.dol apps only": (
        "el programa es boot.elf y RiftWii solo inicia apps boot.dol",
        "このアプリはboot.elfです。RiftWiiはboot.dolのアプリのみ起動できます",
        "o programa é boot.elf e o RiftWii só inicia apps boot.dol",
        "il programma è boot.elf e RiftWii avvia solo app boot.dol",
    ),
    "Apps keep RiftWii's IOS and hardware access.": (
        "Las apps conservan el IOS y el acceso al hardware de RiftWii.",
        "アプリはRiftWiiのIOSとハードウェアへのアクセスを引き継ぎます。",
        "Os apps mantêm o IOS e o acesso ao hardware do RiftWii.",
        "Le app mantengono IOS e accesso hardware di RiftWii.",
    ),
    "When the app exits, it comes back to RiftWii.": (
        "Al salir, la app vuelve a RiftWii.",
        "アプリを終了すると、RiftWiiに戻ります。",
        "Ao sair, o app volta ao RiftWii.",
        "All'uscita, l'app torna a RiftWii.",
    ),
    "When the app exits, it goes back to the Homebrew Channel, which started RiftWii.": (
        "Al salir, la app vuelve al Homebrew Channel, que inició RiftWii.",
        "アプリを終了すると、RiftWiiを起動したHomebrew Channelに戻ります。",
        "Ao sair, o app volta ao Homebrew Channel, que iniciou o RiftWii.",
        "All'uscita, l'app torna all'Homebrew Channel, che ha avviato RiftWii.",
    ),
    "When the app exits, it goes to the Wii Menu, because Quitting a game is set to Wii Menu.": (
        "Al salir, la app va al Menú de Wii, porque Al salir del juego está en Menú de Wii.",
        "アプリを終了すると、「ゲームをやめるとき」がWiiメニューのためWiiメニューに戻ります。",
        "Ao sair, o app vai para o Menu Wii, porque Ao sair do jogo está em Menu Wii.",
        "All'uscita, l'app va al Menu Wii, perché Uscita dal gioco è su Menu Wii.",
    ),
    "1: all apps": (
        "1: todas las apps",
        "1: すべてのアプリ",
        "1: todos os apps",
        "1: tutte le app",
    ),
})
MORE["ko"].update({
    "this app's program is a boot.elf, and RiftWii starts boot.dol apps only": "이 앱은 boot.elf이며 RiftWii는 boot.dol 앱만 시작합니다",
    "Apps keep RiftWii's IOS and hardware access.": "앱은 RiftWii의 IOS와 하드웨어 접근을 유지합니다.",
    "When the app exits, it comes back to RiftWii.": "앱을 종료하면 RiftWii로 돌아옵니다.",
    "When the app exits, it goes back to the Homebrew Channel, which started RiftWii.": "앱을 종료하면 RiftWii를 시작한 홈브류 채널로 돌아갑니다.",
    "When the app exits, it goes to the Wii Menu, because Quitting a game is set to Wii Menu.": "앱을 종료하면 '게임을 종료하면'이 Wii 메뉴로 설정되어 있어 Wii 메뉴로 갑니다.",
    "1: all apps": "1: 모든 앱",
})
MORE["fr"].update({
    "this app's program is a boot.elf, and RiftWii starts boot.dol apps only": "le programme est un boot.elf et RiftWii ne lance que les applis boot.dol",
    "Apps keep RiftWii's IOS and hardware access.": "Les applis gardent l'IOS et l'accès matériel de RiftWii.",
    "When the app exits, it comes back to RiftWii.": "En quittant, l'appli revient à RiftWii.",
    "When the app exits, it goes back to the Homebrew Channel, which started RiftWii.": "En quittant, l'appli revient à la Chaîne Homebrew, qui a lancé RiftWii.",
    "When the app exits, it goes to the Wii Menu, because Quitting a game is set to Wii Menu.": "En quittant, l'appli va au Menu Wii, car Quitter le jeu est réglé sur Menu Wii.",
    "1: all apps": "1 : toutes les applis",
})


T.update({
    "Testing the network...": ('Probando la red...', 'ネットワークをテストしています...', 'Testando a rede...', 'Test della rete in corso...'),
    "Offline": ('Sin conexión', 'オフライン', 'Offline', 'Offline'),
})
KO.update({
    "Testing the network...": "네트워크를 테스트하는 중...",
    "Offline": "오프라인",
})
FR.update({
    "Testing the network...": "Test du réseau...",
    "Offline": "Hors ligne",
})


# Review fixes: player-facing diagnostic results.
T.update({
    "The network could not start. Check the Wii's Internet settings.": (
        "No se pudo iniciar la red. Revisa la configuración de Internet de la Wii.",
        "ネットワークを開始できません。Wiiのインターネット設定を確認してください。",
        "Não foi possível iniciar a rede. Verifique as configurações de Internet do Wii.",
        "Impossibile avviare la rete. Controlla le impostazioni Internet della Wii.",
    ),
    "No HTTP response. Check the connection and try again.": (
        "Sin respuesta HTTP. Revisa la conexión e inténtalo de nuevo.",
        "HTTPの応答がありません。接続を確認して、もう一度お試しください。",
        "Sem resposta HTTP. Verifique a conexão e tente novamente.",
        "Nessuna risposta HTTP. Controlla la connessione e riprova.",
    ),
    "The network is busy. Try again when the download finishes.": (
        "La red está ocupada. Inténtalo cuando termine la descarga.",
        "ネットワークは使用中です。ダウンロードが終わってからお試しください。",
        "A rede está ocupada. Tente quando o download terminar.",
        "La rete è occupata. Riprova al termine del download.",
    ),
})
MORE["ko"].update({
    "The network could not start. Check the Wii's Internet settings.": "네트워크를 시작할 수 없습니다. Wii의 인터넷 설정을 확인하세요.",
    "No HTTP response. Check the connection and try again.": "HTTP 응답이 없습니다. 연결을 확인하고 다시 시도하세요.",
    "The network is busy. Try again when the download finishes.": "네트워크가 사용 중입니다. 다운로드가 끝나면 다시 시도하세요.",
})
MORE["fr"].update({
    "The network could not start. Check the Wii's Internet settings.": "Le réseau ne démarre pas. Vérifiez les paramètres Internet de la Wii.",
    "No HTTP response. Check the connection and try again.": "Aucune réponse HTTP. Vérifiez la connexion et réessayez.",
    "The network is busy. Try again when the download finishes.": "Le réseau est occupé. Réessayez après le téléchargement.",
})


T.update({
    "The USB drive plugged in is a Wii U's own storage drive. RiftWii can't read it, so it leaves it alone. For Wii games on USB, use a drive formatted FAT32 on a computer (NTFS works too).": ('La unidad USB conectada es la unidad de almacenamiento de una Wii U. RiftWii no puede leerla, así que no la usa. Para juegos de Wii por USB, usa una unidad formateada en FAT32 en un ordenador (NTFS también funciona).', '接続されているUSBドライブはWii U本体用の保存ドライブです。RiftWiiは読み込めないため、このドライブは使いません。WiiのゲームをUSBから遊ぶには、パソコンでFAT32にフォーマットしたドライブを使ってください（NTFSも使えます）。', 'A unidade USB conectada é a unidade de armazenamento de um Wii U. O RiftWii não consegue lê-la, então não a usa. Para jogos de Wii pelo USB, use uma unidade formatada em FAT32 em um computador (NTFS também funciona).', "L'unità USB collegata è l'unità di archiviazione di una Wii U. RiftWii non può leggerla, quindi non la usa. Per i giochi Wii da USB, usa un'unità formattata in FAT32 su un computer (funziona anche NTFS)."),
    "1. Use the USB port nearest to the edge.": ('1. Usa el puerto USB más cercano al borde.', '1. 本体の端に近いUSBポートを使ってください。', '1. Use a porta USB mais perto da borda.', '1. Usa la porta USB più vicina al bordo.'),
    "2. For big drives: a Y-cable or their own power.": ('2. Unidades grandes: un cable en Y o su propia alimentación.', '2. 大きなドライブ: Y字ケーブルか専用の電源を。', '2. Unidades grandes: um cabo Y ou alimentação própria.', "2. Unità grandi: un cavo a Y o un'alimentazione propria."),
    "3. FAT32 recommended; NTFS and WBFS work too.": (
        "3. FAT32 recomendado; NTFS y WBFS también sirven.",
        "3. FAT32推奨。NTFSとWBFSも使えます。",
        "3. FAT32 recomendado; NTFS e WBFS também funcionam.",
        "3. FAT32 consigliato; funzionano anche NTFS e WBFS."),
    "4. Games in the /wbfs or /games folder.": ('4. Juegos en la carpeta /wbfs o /games.', '4. ゲームは/wbfsか/gamesフォルダに。', '4. Jogos na pasta /wbfs ou /games.', '4. Giochi nella cartella /wbfs o /games.'),
    "5. A d2x cIOS in slot 249/250/251.": ('5. Un cIOS d2x en el slot 249/250/251.', '5. スロット249/250/251のいずれかにd2x cIOS。', '5. Um cIOS d2x no slot 249/250/251.', '5. Un cIOS d2x nello slot 249/250/251.'),
})
KO.update({
    "The USB drive plugged in is a Wii U's own storage drive. RiftWii can't read it, so it leaves it alone. For Wii games on USB, use a drive formatted FAT32 on a computer (NTFS works too).": "연결된 USB 드라이브는 Wii U 본체의 저장 드라이브입니다. RiftWii는 이 드라이브를 읽을 수 없으므로 사용하지 않습니다. USB로 Wii 게임을 하려면 컴퓨터에서 FAT32로 포맷한 드라이브를 사용하세요 (NTFS도 됩니다).",
    "1. Use the USB port nearest to the edge.": "1. 가장자리에 가장 가까운 USB 포트를 사용하세요.",
    "2. For big drives: a Y-cable or their own power.": "2. 대용량 드라이브: Y자 케이블이나 별도 전원을 사용하세요.",
    "3. FAT32 recommended; NTFS and WBFS work too.": "3. FAT32 권장. NTFS와 WBFS도 지원합니다.",
    "4. Games in the /wbfs or /games folder.": "4. 게임은 /wbfs 또는 /games 폴더에 넣으세요.",
    "5. A d2x cIOS in slot 249/250/251.": "5. 슬롯 249/250/251에 d2x cIOS.",
})
FR.update({
    "The USB drive plugged in is a Wii U's own storage drive. RiftWii can't read it, so it leaves it alone. For Wii games on USB, use a drive formatted FAT32 on a computer (NTFS works too).": "Le stockage USB branché est celui d'une Wii U. RiftWii ne peut pas le lire, il ne l'utilise donc pas. Pour les jeux Wii sur USB, utilisez un stockage formaté en FAT32 sur un PC (NTFS fonctionne aussi).",
    "1. Use the USB port nearest to the edge.": "1. Utilisez le port USB le plus proche du bord.",
    "2. For big drives: a Y-cable or their own power.": "2. Grands stockages : un câble en Y ou leur propre alimentation.",
    "3. FAT32 recommended; NTFS and WBFS work too.": "3. FAT32 conseillé ; NTFS et WBFS fonctionnent aussi.",
    "4. Games in the /wbfs or /games folder.": "4. Les jeux dans le dossier /wbfs ou /games.",
    "5. A d2x cIOS in slot 249/250/251.": "5. Un cIOS d2x dans le slot 249/250/251.",
})


# The whole menu font is font.ttf beside boot.dol, retained in MEM2
# (wii/menu/fullfont.hpp). Said once a session when that file is missing.
T.update({
    "RiftWii's font is missing. Copy apps/riftwii/font.ttf from the RiftWii zip to the SD card.": (
        "Falta la fuente de RiftWii. Copia apps/riftwii/font.ttf del zip de RiftWii a la tarjeta SD.",
        "RiftWiiのフォントがありません。RiftWiiのzipにあるapps/riftwii/font.ttfをSDカードにコピーしてください。",
        "A fonte do RiftWii não está no cartão. Copie apps/riftwii/font.ttf do zip do RiftWii para o cartão SD.",
        "Manca il carattere di RiftWii. Copia apps/riftwii/font.ttf dallo zip di RiftWii sulla scheda SD."),
})
KO.update({
    "RiftWii's font is missing. Copy apps/riftwii/font.ttf from the RiftWii zip to the SD card.": "RiftWii 글꼴이 없습니다. RiftWii zip의 apps/riftwii/font.ttf를 SD 카드에 복사하세요.",
})
FR.update({
    "RiftWii's font is missing. Copy apps/riftwii/font.ttf from the RiftWii zip to the SD card.": "La police de RiftWii est absente. Copiez apps/riftwii/font.ttf du zip de RiftWii sur la carte SD.",
})


T.update({
    "Bring your Nintendont saves?": ("¿Traer tus partidas de Nintendont?", "Nintendontのセーブを持ってきますか?", "Trazer seus saves do Nintendont?", "Portare i salvataggi di Nintendont?"),
    "RiftWii found {1} Nintendont memory cards in {2}. Copy their saves? Nintendont's files are not changed.": (
        "RiftWii encontró {1} tarjetas de Nintendont en {2}. ¿Copiar sus partidas? Los archivos de Nintendont no cambian.",
        "{2}にNintendontのメモリーカードが{1}個あります。セーブをコピーしますか? Nintendontのファイルは変更しません。",
        "O RiftWii achou {1} cartões do Nintendont em {2}. Copiar os saves? Os arquivos do Nintendont não mudam.",
        "RiftWii ha trovato {1} Memory Card di Nintendont in {2}. Copiare i salvataggi? I file di Nintendont non cambiano."),
    "Choose saves": ("Elegir partidas", "セーブを選ぶ", "Escolher saves", "Scegli i salvataggi"),
    "Bring all": ("Traer todas", "すべて持ってくる", "Trazer todos", "Porta tutti"),
    "Bring your Nintendont saves": ("Traer tus partidas de Nintendont", "Nintendontのセーブを持ってくる", "Trazer seus saves do Nintendont", "Porta i salvataggi di Nintendont"),
    "No saves from Nintendont": ("Sin partidas de Nintendont", "Nintendontのセーブがありません", "Nenhum save do Nintendont", "Nessun salvataggio di Nintendont"),
    "RiftWii found no Nintendont memory cards in {1}. Nintendont keeps them in its saves folder when its memory card emulation is on.": (
        "RiftWii no ha encontrado tarjetas de memoria de Nintendont en {1}. Nintendont las guarda en su carpeta saves cuando la emulación de tarjeta de memoria está activada.",
        "{1}にNintendontのメモリーカードが見つかりません。Nintendontはメモリーカードのエミュレートがオンのとき、savesフォルダにカードを保存します。",
        "O RiftWii não encontrou cartões de memória do Nintendont em {1}. O Nintendont os guarda na pasta saves quando a emulação de cartão de memória está ativada.",
        "RiftWii non ha trovato Memory Card di Nintendont in {1}. Nintendont le tiene nella cartella saves quando l'emulazione della Memory Card è attiva."),
    "The Nintendont memory cards RiftWii found hold no saves it can bring.": (
        "Las tarjetas de memoria de Nintendont encontradas no tienen partidas que RiftWii pueda traer.",
        "見つかったNintendontのメモリーカードに、持ってこられるセーブはありません。",
        "Os cartões de memória do Nintendont encontrados não têm saves que o RiftWii possa trazer.",
        "Le Memory Card di Nintendont trovate non contengono salvataggi che RiftWii possa portare."),
    "Press A to tick or untick this save.": ("Pulsa A para marcar o desmarcar esta partida.", "Aでこのセーブの選択を切り替えます。", "Aperte A para marcar ou desmarcar este save.", "Premi A per selezionare o deselezionare questo salvataggio."),
    "This save is damaged, so it cannot be brought.": ("Esta partida está dañada, así que no se puede traer.", "このセーブは壊れているため、持ってこられません。", "Este save está danificado, então não pode ser trazido.", "Questo salvataggio è danneggiato, quindi non può essere portato."),
    "Tick all": ("Marcar todas", "すべて選ぶ", "Marcar todos", "Seleziona tutti"),
    "Ticks every save that can be brought.": ("Marca todas las partidas que se pueden traer.", "持ってこられるセーブをすべて選びます。", "Marca todos os saves que podem ser trazidos.", "Seleziona tutti i salvataggi che si possono portare."),
    "Bring the ticked saves": ("Traer las partidas marcadas", "選んだセーブを持ってくる", "Trazer os saves marcados", "Porta i salvataggi selezionati"),
    "Copies the ticked saves to RiftWii's memory cards. Nintendont's files are not changed.": (
        "Copia las partidas marcadas a las tarjetas de memoria de RiftWii. Los archivos de Nintendont no se cambian.",
        "選んだセーブをRiftWiiのメモリーカードにコピーします。Nintendontのファイルは変更しません。",
        "Copia os saves marcados para os cartões de memória do RiftWii. Os arquivos do Nintendont não são alterados.",
        "Copia i salvataggi selezionati sulle Memory Card di RiftWii. I file di Nintendont non vengono modificati."),
    "Tick the saves you want to bring first.": ("Marca primero las partidas que quieras traer.", "先に持ってきたいセーブを選んでください。", "Marque primeiro os saves que quer trazer.", "Seleziona prima i salvataggi che vuoi portare."),
    "Nintendont saves brought": ("Partidas de Nintendont traídas", "Nintendontのセーブを持ってきました", "Saves do Nintendont trazidos", "Salvataggi di Nintendont portati"),
})
KO.update({
    "Bring your Nintendont saves?": "Nintendont 저장 데이터를 가져올까요?",
    "RiftWii found {1} Nintendont memory cards in {2}. Copy their saves? Nintendont's files are not changed.": "{2}에서 Nintendont 메모리 카드 {1}개를 찾았습니다. 저장 데이터를 복사할까요? Nintendont의 파일은 바뀌지 않습니다.",
    "Choose saves": "저장 데이터 선택",
    "Bring all": "모두 가져오기",
    "Bring your Nintendont saves": "Nintendont 저장 데이터 가져오기",
    "No saves from Nintendont": "Nintendont 저장 데이터 없음",
    "RiftWii found no Nintendont memory cards in {1}. Nintendont keeps them in its saves folder when its memory card emulation is on.": "RiftWii가 {1}에서 Nintendont 메모리 카드를 찾지 못했습니다. Nintendont는 메모리 카드 에뮬레이션이 켜져 있으면 saves 폴더에 카드를 보관합니다.",
    "The Nintendont memory cards RiftWii found hold no saves it can bring.": "찾은 Nintendont 메모리 카드에는 RiftWii가 가져올 수 있는 저장 데이터가 없습니다.",
    "Press A to tick or untick this save.": "A를 눌러 이 저장 데이터를 선택하거나 해제합니다.",
    "This save is damaged, so it cannot be brought.": "이 저장 데이터는 손상되어 가져올 수 없습니다.",
    "Tick all": "모두 선택",
    "Ticks every save that can be brought.": "가져올 수 있는 저장 데이터를 모두 선택합니다.",
    "Bring the ticked saves": "선택한 저장 데이터 가져오기",
    "Copies the ticked saves to RiftWii's memory cards. Nintendont's files are not changed.": "선택한 저장 데이터를 RiftWii의 메모리 카드로 복사합니다. Nintendont의 파일은 바뀌지 않습니다.",
    "Tick the saves you want to bring first.": "먼저 가져올 저장 데이터를 선택하세요.",
    "Nintendont saves brought": "Nintendont 저장 데이터를 가져왔습니다",
})
FR.update({
    "Bring your Nintendont saves?": "Récupérer vos sauvegardes Nintendont ?",
    "RiftWii found {1} Nintendont memory cards in {2}. Copy their saves? Nintendont's files are not changed.": "RiftWii a trouvé {1} cartes de Nintendont dans {2}. Copier les sauvegardes ? Ses fichiers ne sont pas modifiés.",
    "Choose saves": "Choisir les sauvegardes",
    "Bring all": "Tout récupérer",
    "Bring your Nintendont saves": "Récupérer vos sauvegardes Nintendont",
    "No saves from Nintendont": "Aucune sauvegarde Nintendont",
    "RiftWii found no Nintendont memory cards in {1}. Nintendont keeps them in its saves folder when its memory card emulation is on.": "RiftWii n'a trouvé aucune carte mémoire Nintendont dans {1}. Nintendont les garde dans son dossier saves quand l'émulation de carte mémoire est activée.",
    "The Nintendont memory cards RiftWii found hold no saves it can bring.": "Les cartes mémoire Nintendont trouvées ne contiennent aucune sauvegarde que RiftWii puisse récupérer.",
    "Press A to tick or untick this save.": "Appuyez sur A pour cocher ou décocher cette sauvegarde.",
    "This save is damaged, so it cannot be brought.": "Cette sauvegarde est endommagée, elle ne peut donc pas être récupérée.",
    "Tick all": "Tout cocher",
    "Ticks every save that can be brought.": "Coche toutes les sauvegardes qui peuvent être récupérées.",
    "Bring the ticked saves": "Récupérer les sauvegardes cochées",
    "Copies the ticked saves to RiftWii's memory cards. Nintendont's files are not changed.": "Copie les sauvegardes cochées sur les cartes mémoire de RiftWii. Les fichiers de Nintendont ne sont pas modifiés.",
    "Tick the saves you want to bring first.": "Cochez d'abord les sauvegardes à récupérer.",
    "Nintendont saves brought": "Sauvegardes Nintendont récupérées",
})


# Recovery distinguishes an interrupted installer, a normal return and a refused hand-off.
T.update({
    "The installer ran, but the channel is still version {1}.": (
        "El instalador se ejecutó, pero el canal sigue en la versión {1}.",
        "インストーラーは実行されましたが、チャンネルはまだバージョン{1}です。",
        "O instalador foi executado, mas o canal ainda está na versão {1}.",
        "L'installer è stato eseguito, ma il canale è ancora alla versione {1}."),
    "The channel installer ({1}) is missing or damaged": (
        "El instalador del canal ({1}) falta o está dañado",
        "チャンネルのインストーラー ({1}) がないか、破損しています",
        "O instalador do canal ({1}) está ausente ou danificado",
        "L'installer del canale ({1}) è assente o danneggiato"),
    "{1} could not be read again after the IOS restart": (
        "{1} no se pudo leer de nuevo tras reiniciar el IOS",
        "IOSの再起動後、{1} をもう一度読み込めませんでした",
        "Não foi possível ler {1} novamente após reiniciar o IOS",
        "Impossibile leggere di nuovo {1} dopo il riavvio dell'IOS"),
    "RiftWii opened the installer and hasn't seen it finish. A problem report with sd:/riftwii/channel.log helps.": (
        "RiftWii abrió el instalador y no ha visto que termine. Un informe del problema con sd:/riftwii/channel.log ayuda.",
        "RiftWiiはインストーラーを開きましたが、終了を確認できていません。問題の報告にsd:/riftwii/channel.logを付けてください。",
        "O RiftWii abriu o instalador e não viu ele terminar. Um relatório do problema com sd:/riftwii/channel.log ajuda.",
        "RiftWii ha aperto l'installer e non ne ha visto la fine. Una segnalazione con sd:/riftwii/channel.log è utile."),
    "The channel installer could not be opened: {1}.": (
        "No se pudo abrir el instalador del canal: {1}.",
        "チャンネルのインストーラーを開けませんでした: {1}。",
        "Não foi possível abrir o instalador do canal: {1}.",
        "Impossibile aprire l'installer del canale: {1}."),
    "the SD card would not save a note before the installer (is it locked?)": (
        "la tarjeta SD no guardó la nota antes de abrir el instalador (¿está bloqueada?)",
        "SDカードにインストーラーを開く前の記録を保存できませんでした (ロックされていますか？)",
        "o cartão SD não salvou a nota antes do instalador (está bloqueado?)",
        "la scheda SD non ha salvato la nota prima dell'installer (è bloccata?)"),
    "RiftWii can't leave a note on the SD card, so if the installer hangs the next start won't know": (
        "RiftWii no puede dejar una nota en la tarjeta SD, así que el próximo inicio no sabrá si el instalador se bloquea",
        "RiftWiiはSDカードに記録を残せないため、インストーラーが止まっても次の起動では確認できません",
        "O RiftWii não pode deixar uma nota no cartão SD, então o próximo início não saberá se o instalador travar",
        "RiftWii non può lasciare una nota sulla scheda SD, quindi il prossimo avvio non saprà se l'installer si blocca"),
    "Open anyway": ("Abrir de todos modos", "それでも開く", "Abrir mesmo assim", "Apri comunque"),
})
KO.update({
    "The channel installer ({1}) is missing or damaged": "채널 설치 프로그램 ({1})이 없거나 손상되었습니다",
    "{1} could not be read again after the IOS restart": "IOS를 다시 시작한 뒤 {1}을(를) 다시 읽지 못했습니다",
    "The installer ran, but the channel is still version {1}.": "설치 프로그램이 실행되었지만 채널은 여전히 버전 {1}입니다.",
    "RiftWii opened the installer and hasn't seen it finish. A problem report with sd:/riftwii/channel.log helps.":
        "RiftWii가 설치 프로그램을 열었지만 완료를 확인하지 못했습니다. sd:/riftwii/channel.log가 포함된 문제 보고가 도움이 됩니다.",
    "The channel installer could not be opened: {1}.": "채널 설치 프로그램을 열지 못했습니다: {1}.",
    "the SD card would not save a note before the installer (is it locked?)":
        "SD 카드에 설치 프로그램을 열기 전 기록을 저장하지 못했습니다 (잠겨 있나요?)",
    "RiftWii can't leave a note on the SD card, so if the installer hangs the next start won't know":
        "RiftWii가 SD 카드에 기록을 남길 수 없어 설치 프로그램이 멈춰도 다음 시작에서는 알 수 없습니다",
    "Open anyway": "그래도 열기",
})
FR.update({
    "The channel installer ({1}) is missing or damaged": "L'installateur de la chaîne ({1}) est absent ou endommagé",
    "{1} could not be read again after the IOS restart": "Impossible de relire {1} après le redémarrage de l'IOS",
    "The installer ran, but the channel is still version {1}.": "L'installateur a été exécuté, mais la chaîne est toujours en version {1}.",
    "RiftWii opened the installer and hasn't seen it finish. A problem report with sd:/riftwii/channel.log helps.":
        "RiftWii a ouvert l'installateur sans en voir la fin. Un rapport de problème avec sd:/riftwii/channel.log est utile.",
    "The channel installer could not be opened: {1}.": "Impossible d'ouvrir l'installateur de la chaîne : {1}.",
    "the SD card would not save a note before the installer (is it locked?)":
        "la carte SD n'a pas enregistré de note avant l'installateur (est-elle verrouillée ?)",
    "RiftWii can't leave a note on the SD card, so if the installer hangs the next start won't know":
        "RiftWii ne peut pas laisser de note sur la carte SD ; si l'installateur se bloque, le prochain démarrage ne le saura pas",
    "Open anyway": "Ouvrir quand même",
})


T.update({
    # Settings > Online > My RiiTag
    "My RiiTag": ("Mi RiiTag", "マイRiiTag", "Minha RiiTag", "La mia RiiTag"),
    "Refresh": ("Actualizar", "更新", "Atualizar", "Aggiorna"),
    "Downloading your tag...": ("Descargando tu tag...", "タグをダウンロード中...", "Baixando sua tag...", "Download della tua tag..."),
    "No tag to show": ("No hay tag que mostrar", "表示するタグがありません", "Nenhuma tag para mostrar", "Nessuna tag da mostrare"),
    "There is not enough free memory to show your tag.": (
        "No hay suficiente memoria libre para mostrar tu tag.",
        "タグを表示するための空きメモリが足りません。",
        "Não há memória livre suficiente para mostrar sua tag.",
        "Non c'è abbastanza memoria libera per mostrare la tua tag."),
    "Your tag could not be downloaded: {1}. Press A to try again.": (
        "No se pudo descargar tu tag: {1}. Pulsa A para intentarlo de nuevo.",
        "タグをダウンロードできませんでした: {1}。Aでもう一度試します。",
        "Não foi possível baixar sua tag: {1}. Aperte A para tentar de novo.",
        "Impossibile scaricare la tua tag: {1}. Premi A per riprovare."),
    "Your tag from riitag.t0g3pii.de, for the Discord ID riitag_id in sd:/riftwii/settings.txt. It shows the game you last played when riitag_key is set too.": (
        "Tu tag de riitag.t0g3pii.de, del ID de Discord riitag_id en sd:/riftwii/settings.txt. Muestra el último juego que jugaste si riitag_key también está puesto.",
        "riitag.t0g3pii.deのタグです (sd:/riftwii/settings.txtのriitag_idのDiscord ID)。riitag_keyも設定すると、最後に遊んだゲームが表示されます。",
        "Sua tag de riitag.t0g3pii.de, do ID do Discord riitag_id em sd:/riftwii/settings.txt. Ela mostra o último jogo que você jogou se riitag_key também estiver definido.",
        "La tua tag da riitag.t0g3pii.de, per l'ID Discord riitag_id in sd:/riftwii/settings.txt. Mostra l'ultimo gioco a cui hai giocato se è impostato anche riitag_key."),
})
KO.update({
    "My RiiTag": "내 RiiTag",
    "Refresh": "새로 고침",
    "Downloading your tag...": "태그를 다운로드하는 중...",
    "No tag to show": "표시할 태그가 없습니다",
    "There is not enough free memory to show your tag.": "태그를 표시할 여유 메모리가 부족합니다.",
    "Your tag could not be downloaded: {1}. Press A to try again.": "태그를 다운로드하지 못했습니다: {1}. A를 눌러 다시 시도하세요.",
    "Your tag from riitag.t0g3pii.de, for the Discord ID riitag_id in sd:/riftwii/settings.txt. It shows the game you last played when riitag_key is set too.":
        "sd:/riftwii/settings.txt의 riitag_id(Discord ID)에 해당하는 riitag.t0g3pii.de의 태그입니다. riitag_key도 설정하면 마지막으로 플레이한 게임이 표시됩니다.",
})
FR.update({
    "My RiiTag": "Ma RiiTag",
    "Refresh": "Actualiser",
    "Downloading your tag...": "Téléchargement de votre tag...",
    "No tag to show": "Aucun tag à afficher",
    "There is not enough free memory to show your tag.": "Il n'y a pas assez de mémoire libre pour afficher votre tag.",
    "Your tag could not be downloaded: {1}. Press A to try again.": "Impossible de télécharger votre tag : {1}. Appuyez sur A pour réessayer.",
    "Your tag from riitag.t0g3pii.de, for the Discord ID riitag_id in sd:/riftwii/settings.txt. It shows the game you last played when riitag_key is set too.":
        "Votre tag de riitag.t0g3pii.de, pour l'ID Discord riitag_id de sd:/riftwii/settings.txt. Il affiche le dernier jeu joué si riitag_key est aussi défini.",
})

T.update({
    # The game page: its box up close
    "There is no box art for this game yet.": (
        "Aún no hay portada para este juego.",
        "このゲームのパッケージ画像はまだありません。",
        "Ainda não há capa para este jogo.",
        "Non c'è ancora una copertina per questo gioco."),
    "Back of the box": ("Parte trasera", "裏面", "Verso da caixa", "Retro della confezione"),
    "Front of the box": ("Parte delantera", "表面", "Frente da caixa", "Fronte della confezione"),
})
KO.update({
    "There is no box art for this game yet.": "이 게임의 패키지 이미지가 아직 없습니다.",
    "Back of the box": "뒷면",
    "Front of the box": "앞면",
})
FR.update({
    "There is no box art for this game yet.": "Pas encore de jaquette pour ce jeu.",
    "Back of the box": "Dos de la boîte",
    "Front of the box": "Face de la boîte",
})
T.update({
    # The game page's disc, up close and spinning
    "Spin": ("Girar", "回す", "Girar", "Gira"),
})
KO.update({
    "Spin": "돌리기",
})
FR.update({
    "Spin": "Faire tourner",
})

T.update({
    # Settings > Music file (the player's own menu music) and its picker
    "Music file": ("Archivo de música", "音楽ファイル", "Arquivo de música", "File musicale"),
    "RiftWii's own": ("La de RiftWii", "RiftWiiのもの", "A do RiftWii", "Quella di RiftWii"),
    "{1} (shuffled)": ("{1} (aleatorio)", "{1} (シャッフル)", "{1} (aleatório)", "{1} (casuale)"),
    "Menu music is off. Turn it on first.": (
        "La música del menú está desactivada. Actívala primero.",
        "メニューの音楽がオフです。先にオンにしてください。",
        "A música do menu está desligada. Ligue-a primeiro.",
        "La musica del menu è disattivata. Prima attivala."),
    "RiftWii's own music": ("La música de RiftWii", "RiftWiiの音楽", "A música do RiftWii", "La musica di RiftWii"),
    "Up a folder": ("Subir una carpeta", "ひとつ上のフォルダ", "Subir uma pasta", "Cartella superiore"),
    "Shuffle this folder": ("Esta carpeta en aleatorio", "このフォルダをシャッフル", "Esta pasta em aleatório", "Questa cartella in casuale"),
    "Shuffle": ("Aleatorio", "シャッフル", "Aleatório", "Casuale"),
    "Pick a song (.ogg or .mp3) or a playlist (.m3u/.m3u8), or open a folder and pick Shuffle this folder to hear all its songs in a shuffled order.": (
        "Elige una canción (.ogg o .mp3) o una lista (.m3u/.m3u8), o abre una carpeta y elige Esta carpeta en aleatorio para oír todas sus canciones en orden aleatorio.",
        "曲 (.ogg か .mp3) かプレイリスト (.m3u/.m3u8) を選ぶか、フォルダを開いて「このフォルダをシャッフル」を選ぶと、その中の曲をすべてシャッフルで流します。",
        "Escolha uma música (.ogg ou .mp3) ou uma playlist (.m3u/.m3u8), ou abra uma pasta e escolha Esta pasta em aleatório para ouvir todas as músicas dela em ordem aleatória.",
        "Scegli un brano (.ogg o .mp3) o una playlist (.m3u/.m3u8), oppure apri una cartella e scegli Questa cartella in casuale per sentire tutti i suoi brani in ordine casuale."),
    "There is no USB drive, or RiftWii has not finished reading it yet.": (
        "No hay unidad USB, o RiftWii aún no ha terminado de leerla.",
        "USBドライブがないか、RiftWiiがまだ読み終えていません。",
        "Não há unidade USB, ou o RiftWii ainda não terminou de lê-la.",
        "Non c'è un'unità USB, oppure RiftWii non ha ancora finito di leggerla."),
    "There are no .ogg or .mp3 songs in this folder or the folders in it.": (
        "No hay canciones .ogg ni .mp3 en esta carpeta ni en sus carpetas.",
        "このフォルダとその中のフォルダに .ogg や .mp3 の曲がありません。",
        "Não há músicas .ogg nem .mp3 nesta pasta nem nas pastas dentro dela.",
        "Non ci sono brani .ogg o .mp3 in questa cartella né nelle sue cartelle."),
})
KO.update({
    "Music file": "음악 파일",
    "RiftWii's own": "RiftWii 기본",
    "{1} (shuffled)": "{1} (셔플)",
    "Menu music is off. Turn it on first.": "메뉴 음악이 꺼져 있습니다. 먼저 켜 주세요.",
    "RiftWii's own music": "RiftWii 기본 음악",
    "Up a folder": "상위 폴더",
    "Shuffle this folder": "이 폴더 셔플",
    "Shuffle": "셔플",
    "Pick a song (.ogg or .mp3) or a playlist (.m3u/.m3u8), or open a folder and pick Shuffle this folder to hear all its songs in a shuffled order.":
        "곡(.ogg 또는 .mp3)이나 재생 목록(.m3u/.m3u8)을 고르거나, 폴더를 열고 '이 폴더 셔플'을 고르면 그 안의 모든 곡을 섞어서 재생합니다.",
    "There is no USB drive, or RiftWii has not finished reading it yet.":
        "USB 드라이브가 없거나 RiftWii가 아직 다 읽지 못했습니다.",
    "There are no .ogg or .mp3 songs in this folder or the folders in it.":
        "이 폴더와 그 안의 폴더에 .ogg나 .mp3 곡이 없습니다.",
})
FR.update({
    "Music file": "Fichier musical",
    "RiftWii's own": "Celle de RiftWii",
    "{1} (shuffled)": "{1} (aléatoire)",
    "Menu music is off. Turn it on first.": "La musique du menu est désactivée. Activez-la d'abord.",
    "RiftWii's own music": "La musique de RiftWii",
    "Up a folder": "Dossier parent",
    "Shuffle this folder": "Ce dossier en aléatoire",
    "Shuffle": "Aléatoire",
    "Pick a song (.ogg or .mp3) or a playlist (.m3u/.m3u8), or open a folder and pick Shuffle this folder to hear all its songs in a shuffled order.":
        "Choisissez un morceau (.ogg ou .mp3) ou une playlist (.m3u/.m3u8), ou ouvrez un dossier et choisissez Ce dossier en aléatoire pour écouter tous ses morceaux dans un ordre aléatoire.",
    "There is no USB drive, or RiftWii has not finished reading it yet.":
        "Il n'y a pas de disque USB, ou RiftWii n'a pas encore fini de le lire.",
    "There are no .ogg or .mp3 songs in this folder or the folders in it.":
        "Il n'y a aucun morceau .ogg ou .mp3 dans ce dossier ni dans ses sous-dossiers.",
})


# Data-only emulators. Their authors supply the individual setting labels.
T.update({
    "Emulators": ("Emuladores", "エミュレータ", "Emuladores", "Emulatori"),
    "Emulator defaults": ("Valores del emulador", "エミュレータの標準設定", "Padrões do emulador", "Valori dell'emulatore"),
    "Started with {1} ({2}).": ("Se inicia con {1} ({2}).", "{1} ({2})で起動します。", "Inicia com {1} ({2}).", "Si avvia con {1} ({2})."),
    "Could not save emulator settings.": (
        "No se pudieron guardar los ajustes del emulador.",
        "エミュレータの設定を保存できません。", "Não foi possível salvar as configurações do emulador.",
        "Impossibile salvare le impostazioni dell'emulatore."),
    "The emulator arguments are invalid or too long. See session.log.": (
        "Los argumentos del emulador no son válidos o son demasiado largos. Consulta session.log.",
        "起動するための設定が正しくないか、長すぎます。session.logを確認してください。",
        "Os argumentos do emulador são inválidos ou longos demais. Veja session.log.",
        "Gli argomenti dell'emulatore non sono validi o sono troppo lunghi. Vedi session.log."),
})
KO.update({
    "Emulators": "에뮬레이터",
    "Emulator defaults": "에뮬레이터 기본값",
    "Started with {1} ({2}).": "{1} ({2})(으)로 시작합니다.",
    "Could not save emulator settings.": "에뮬레이터 설정을 저장하지 못했습니다.",
    "The emulator arguments are invalid or too long. See session.log.": "에뮬레이터 인수가 올바르지 않거나 너무 깁니다. session.log를 확인하세요.",
})
FR.update({
    "Emulators": "Émulateurs",
    "Emulator defaults": "Réglages de l'émulateur",
    "Started with {1} ({2}).": "Démarre avec {1} ({2}).",
    "Could not save emulator settings.": "Impossible d'enregistrer les réglages de l'émulateur.",
    "The emulator arguments are invalid or too long. See session.log.": "Les arguments de l'émulateur sont incorrects ou trop longs. Consultez session.log.",
})


# Emulator game covers.
T.update({
    "Covers for emulator games": (
        "Carátulas de juegos de emulador",
        "エミュレータのゲームのカバー",
        "Capas de jogos de emulador",
        "Copertine dei giochi emulati"),
    "SteamGridDB covers": (
        "Carátulas de SteamGridDB",
        "SteamGridDBのカバー",
        "Capas do SteamGridDB",
        "Copertine SteamGridDB"),
    "Key found": (
        "Clave encontrada",
        "キーあり",
        "Chave encontrada",
        "Chiave trovata"),
    "No API key": (
        "Sin clave API",
        "APIキーなし",
        "Sem chave de API",
        "Nessuna chiave API"),
    "Getting covers: {1} left": (
        "Descargando carátulas: quedan {1}",
        "カバーを取得中：残り{1}",
        "Baixando capas: faltam {1}",
        "Scaricamento copertine: {1} rimaste"),
})
KO.update({
    "Covers for emulator games": "에뮬레이터 게임 표지",
    "SteamGridDB covers": "SteamGridDB 표지",
    "Key found": "키 있음",
    "No API key": "API 키 없음",
    "Getting covers: {1} left": "표지 받는 중: {1}개 남음",
})
FR.update({
    "Covers for emulator games": "Jaquettes des jeux émulés",
    "SteamGridDB covers": "Jaquettes SteamGridDB",
    "Key found": "Clé trouvée",
    "No API key": "Aucune clé API",
    "Getting covers: {1} left": "Téléchargement des jaquettes : {1} restantes",
})


T.update({
    "Emulator covers // libretro-thumbnails contributors, MobyGames and Fandom. Optional covers: SteamGridDB contributors. Original artwork belongs to the games' developers and publishers.": (
        "Carátulas de emuladores // colaboradores de libretro-thumbnails, MobyGames y Fandom. Carátulas opcionales: colaboradores de SteamGridDB. El arte original pertenece a los creadores y editores de los juegos.",
        "エミュレータのカバー // libretro-thumbnailsの参加者、MobyGames、Fandom。予備のカバー：SteamGridDBの参加者。元の画像はゲームの開発者と発売元のものです。",
        "Capas de emuladores // colaboradores do libretro-thumbnails, MobyGames e Fandom. Capas opcionais: colaboradores do SteamGridDB. A arte original pertence aos criadores e editores dos jogos.",
        "Copertine degli emulatori // collaboratori di libretro-thumbnails, MobyGames e Fandom. Copertine opzionali: collaboratori di SteamGridDB. La grafica originale appartiene agli sviluppatori e agli editori dei giochi."),
})
KO.update({"Emulator covers // libretro-thumbnails contributors, MobyGames and Fandom. Optional covers: SteamGridDB contributors. Original artwork belongs to the games' developers and publishers.": "에뮬레이터 표지 // libretro-thumbnails 기여자, MobyGames, Fandom. 선택 표지: SteamGridDB 기여자. 원본 그림은 게임 개발자와 배급사의 소유입니다."})
FR.update({"Emulator covers // libretro-thumbnails contributors, MobyGames and Fandom. Optional covers: SteamGridDB contributors. Original artwork belongs to the games' developers and publishers.": "Jaquettes des émulateurs // contributeurs de libretro-thumbnails, MobyGames et Fandom. Jaquettes facultatives : contributeurs de SteamGridDB. Les images originales appartiennent aux créateurs et éditeurs des jeux."})


# Missing selected mod files and partial USB scans.
T.update({
    "Mod files are missing": (
        "Faltan archivos del mod",
        "MODのファイルがありません",
        "Faltam arquivos do mod",
        "Mancano file della mod"),
    "Some mod files are missing. Their file or memory changes will be left out. Copy the files and try again, or review the list to play anyway.": (
        "Faltan archivos del mod. Sus cambios de archivos o memoria no se aplicarán. Copia los archivos y reintenta, o revisa la lista para jugar de todos modos.",
        "MODの一部のファイルがありません。そのファイルやメモリの変更は行いません。ファイルをコピーしてやり直すか、一覧を確認してそのまま遊んでください。",
        "Faltam arquivos do mod. Suas alterações de arquivos ou memória não serão aplicadas. Copie os arquivos e tente de novo, ou confira a lista para jogar mesmo assim.",
        "Mancano file della mod. Le loro modifiche a file o memoria saranno saltate. Copia i file e riprova, oppure controlla l'elenco per giocare comunque."),
    "Review files": (
        "Ver archivos",
        "ファイルを確認",
        "Ver arquivos",
        "Controlla file"),
    "Play anyway": (
        "Jugar igualmente",
        "そのまま遊ぶ",
        "Jogar mesmo assim",
        "Gioca comunque"),
    "and {1} more": (
        "y {1} más",
        "ほか{1}件",
        "e mais {1}",
        "e altri {1}"),
    # {1} is the mod's XML file; the missing files and folders follow.
    "Missing for {1}:": (
        "Faltan para {1}:",
        "{1}に見つからないもの:",
        "Faltando para {1}:",
        "Mancano per {1}:"),
    "USB: {1} partition(s) could not be opened. See Drives.": (
        "USB: no se pudieron abrir {1} particiones. Ve a Unidades.",
        "USB: {1}個のパーティションを開けませんでした。ドライブを確認してください。",
        "USB: não foi possível abrir {1} partições. Veja Unidades.",
        "USB: impossibile aprire {1} partizioni. Vedi Unità."),
    "{1} MiB": (
        "{1} MiB",
        "{1} MiB",
        "{1} MiB",
        "{1} MiB"),
    "Check this partition on a computer, then choose Look for games again. Other partitions' games are kept.": (
        "Revisa esta partición en un ordenador y elige Buscar juegos de nuevo. Los juegos de otras particiones se conservan.",
        "パソコンでこのパーティションを確認してから、もう一度ゲームを探してください。ほかのパーティションのゲームは表示したままです。",
        "Verifique esta partição em um computador e escolha Buscar jogos novamente. Os jogos das outras partições são mantidos.",
        "Controlla questa partizione su un computer, poi scegli Cerca giochi di nuovo. I giochi delle altre partizioni restano disponibili."),
    "USB partition {1} could not be opened": (
        "No se pudo abrir la partición USB {1}",
        "USBのパーティション{1}を開けません",
        "Não foi possível abrir a partição USB {1}",
        "Impossibile aprire la partizione USB {1}"),
    "The partition could not be read from the drive.": (
        "No se pudo leer la partición de la unidad.",
        "ドライブからパーティションを読み込めませんでした。",
        "Não foi possível ler a partição da unidade.",
        "Impossibile leggere la partizione dall'unità."),
    "RiftWii cannot read exFAT. Move these games to a FAT32 or NTFS partition.": (
        "RiftWii no puede leer exFAT. Mueve estos juegos a una partición FAT32 o NTFS.",
        "RiftWiiはexFATを読み込めません。このゲームをFAT32かNTFSのパーティションに移してください。",
        "O RiftWii não pode ler exFAT. Mova estes jogos para uma partição FAT32 ou NTFS.",
        "RiftWii non può leggere exFAT. Sposta questi giochi in una partizione FAT32 o NTFS."),
    "The {1} data could not be read.": (
        "No se pudieron leer los datos {1}.",
        "{1}のデータを読み込めませんでした。",
        "Não foi possível ler os dados {1}.",
        "Impossibile leggere i dati {1}."),
    "RiftWii could not read this partition as FAT32, NTFS or WBFS.": (
        "RiftWii no pudo leer esta partición como FAT32, NTFS o WBFS.",
        "RiftWiiはこのパーティションをFAT32、NTFS、WBFSとして読み込めませんでした。",
        "O RiftWii não conseguiu ler esta partição como FAT32, NTFS ou WBFS.",
        "RiftWii non ha potuto leggere questa partizione come FAT32, NTFS o WBFS."),
})
KO.update({
    "Mod files are missing": "모드 파일이 없습니다",
    "Some mod files are missing. Their file or memory changes will be left out. Copy the files and try again, or review the list to play anyway.": "일부 모드 파일이 없습니다. 해당 파일이나 메모리 변경은 적용되지 않습니다. 파일을 복사하고 다시 시도하거나, 목록을 확인한 뒤 그대로 플레이하세요.",
    "Review files": "파일 확인",
    "Play anyway": "그대로 플레이",
    "and {1} more": "그 외 {1}개",
    "Missing for {1}:": "{1}에 없는 항목:",
    "USB: {1} partition(s) could not be opened. See Drives.": "USB: 파티션 {1}개를 열지 못했습니다. 드라이브를 확인하세요.",
    "{1} MiB": "{1} MiB",
    "Check this partition on a computer, then choose Look for games again. Other partitions' games are kept.": "컴퓨터에서 이 파티션을 확인한 뒤 게임 다시 찾기를 선택하세요. 다른 파티션의 게임은 유지됩니다.",
    "USB partition {1} could not be opened": "USB 파티션 {1}을 열지 못했습니다",
    "The partition could not be read from the drive.": "드라이브에서 파티션을 읽지 못했습니다.",
    "RiftWii cannot read exFAT. Move these games to a FAT32 or NTFS partition.": "RiftWii는 exFAT를 읽을 수 없습니다. 이 게임들을 FAT32 또는 NTFS 파티션으로 옮기세요.",
    "The {1} data could not be read.": "{1} 데이터를 읽지 못했습니다.",
    "RiftWii could not read this partition as FAT32, NTFS or WBFS.": "RiftWii가 이 파티션을 FAT32, NTFS 또는 WBFS로 읽지 못했습니다.",
})
FR.update({
    "Mod files are missing": "Des fichiers du mod manquent",
    "Some mod files are missing. Their file or memory changes will be left out. Copy the files and try again, or review the list to play anyway.": "Des fichiers du mod manquent. Leurs changements de fichiers ou de mémoire seront ignorés. Copiez les fichiers et réessayez, ou consultez la liste pour jouer quand même.",
    "Review files": "Voir les fichiers",
    "Play anyway": "Jouer quand même",
    "and {1} more": "et {1} de plus",
    "Missing for {1}:": "Manquant pour {1} :",
    "USB: {1} partition(s) could not be opened. See Drives.": "USB : {1} partition(s) non ouverte(s). Voir Supports.",
    "{1} MiB": "{1} Mio",
    "Check this partition on a computer, then choose Look for games again. Other partitions' games are kept.": "Vérifiez cette partition sur un ordinateur, puis choisissez Rechercher les jeux à nouveau. Les jeux des autres partitions restent disponibles.",
    "USB partition {1} could not be opened": "La partition USB {1} n'a pas pu être ouverte",
    "The partition could not be read from the drive.": "La partition n'a pas pu être lue sur le lecteur.",
    "RiftWii cannot read exFAT. Move these games to a FAT32 or NTFS partition.": "RiftWii ne peut pas lire exFAT. Déplacez ces jeux vers une partition FAT32 ou NTFS.",
    "The {1} data could not be read.": "Les données {1} n'ont pas pu être lues.",
    "RiftWii could not read this partition as FAT32, NTFS or WBFS.": "RiftWii n'a pas pu lire cette partition en FAT32, NTFS ou WBFS.",
})


# A pack's own files on the SD card are unavailable for this launch.
T.update({
    "This pack can't save to the SD card": (
        "El pack no puede guardar en la SD",
        "このパックはSDカードに保存できません",
        "O pacote não pode salvar no cartão SD",
        "Il pacchetto non può salvare sulla SD"),
    "Mods that keep files on the SD card, like Pulsar packs, won't find or save their settings, ghosts or leaderboards this time. Your files on the SD card are safe.": (
        "Los mods que usan la tarjeta SD, como los packs de Pulsar, no podrán leer ni guardar sus ajustes, fantasmas ni clasificaciones esta vez. Tus archivos de la tarjeta SD están a salvo.",
        "Pulsarパックなど、SDカードを使うMODは、今回は設定、ゴースト、ランキングを読み込んだり保存したりできません。SDカードにあるファイルはそのままです。",
        "Mods que usam o cartão SD, como os pacotes Pulsar, não vão ler nem salvar suas configurações, fantasmas ou rankings desta vez. Seus arquivos no cartão SD estão seguros.",
        "Le mod che usano la scheda SD, come i pacchetti Pulsar, stavolta non potranno leggere né salvare impostazioni, fantasmi o classifiche. I file sulla scheda SD sono al sicuro."),
    "RiftWii couldn't connect the pack's program to the SD card.": (
        "RiftWii no pudo conectar el programa del pack a la tarjeta SD.",
        "RiftWiiはパックのプログラムからSDカードを使えるようにできませんでした。",
        "O RiftWii não conseguiu conectar o programa do pacote ao cartão SD.",
        "RiftWii non è riuscito a collegare il programma del pacchetto alla scheda SD."),
    "The selected code mod uses the SD card directly.": (
        "El mod de códigos seleccionado usa la tarjeta SD directamente.",
        "選んだコードMODはSDカードを直接使います。",
        "O mod de códigos selecionado usa o cartão SD diretamente.",
        "La mod di codici selezionata usa direttamente la scheda SD."),
    "RiftWii couldn't open the SD card for the game.": (
        "RiftWii no pudo abrir la tarjeta SD para el juego.",
        "RiftWiiはゲーム用にSDカードを開けませんでした。",
        "O RiftWii não conseguiu abrir o cartão SD para o jogo.",
        "RiftWii non è riuscito ad aprire la scheda SD per il gioco."),
    "RiftWii couldn't find the SD card's main folder.": (
        "RiftWii no encontró la carpeta principal de la tarjeta SD.",
        "RiftWiiはSDカードの一番上のフォルダを見つけられませんでした。",
        "O RiftWii não encontrou a pasta principal do cartão SD.",
        "RiftWii non ha trovato la cartella principale della scheda SD."),
    "RiftWii couldn't find how this game opens files.": (
        "RiftWii no pudo identificar cómo abre archivos este juego.",
        "RiftWiiはこのゲームがファイルを開く方法を見つけられませんでした。",
        "O RiftWii não descobriu como este jogo abre arquivos.",
        "RiftWii non è riuscito a capire come questo gioco apre i file."),
    "The game is missing some functions needed for SD card access.": (
        "Al juego le faltan funciones necesarias para acceder a la tarjeta SD.",
        "このゲームにはSDカードを使うための機能が一部ありません。",
        "Faltam no jogo algumas funções necessárias para acessar o cartão SD.",
        "Al gioco mancano alcune funzioni per accedere alla scheda SD."),
    "RiftWii couldn't connect one of the game's file functions to the SD card.": (
        "RiftWii no pudo conectar una función de archivos del juego a la tarjeta SD.",
        "RiftWiiはゲームのファイル機能の一部をSDカードにつなげませんでした。",
        "O RiftWii não conseguiu conectar uma função de arquivos do jogo ao cartão SD.",
        "RiftWii non è riuscito a collegare una funzione del gioco per i file alla scheda SD."),
    "A test switch turned off SD card access for packs.": (
        "Una opción de prueba desactivó el acceso de los packs a la tarjeta SD.",
        "テスト設定でパックからのSDカードへのアクセスを止めました。",
        "Uma opção de teste desativou o acesso dos pacotes ao cartão SD.",
        "Un'opzione di prova ha disattivato l'accesso dei pacchetti alla scheda SD."),
})
KO.update({
    "This pack can't save to the SD card": "이 팩은 SD 카드에 저장할 수 없습니다",
    "Mods that keep files on the SD card, like Pulsar packs, won't find or save their settings, ghosts or leaderboards this time. Your files on the SD card are safe.": "Pulsar 팩처럼 SD 카드에 파일을 보관하는 모드는 이번에 설정, 고스트, 순위표를 읽거나 저장할 수 없습니다. SD 카드에 있는 파일은 그대로 남습니다.",
    "RiftWii couldn't connect the pack's program to the SD card.": "RiftWii가 팩의 프로그램을 SD 카드에 연결하지 못했습니다.",
    "The selected code mod uses the SD card directly.": "선택한 코드 모드는 SD 카드를 직접 사용합니다.",
    "RiftWii couldn't open the SD card for the game.": "RiftWii가 게임에 사용할 SD 카드를 열지 못했습니다.",
    "RiftWii couldn't find the SD card's main folder.": "RiftWii가 SD 카드의 최상위 폴더를 찾지 못했습니다.",
    "RiftWii couldn't find how this game opens files.": "RiftWii가 이 게임에서 파일을 여는 방법을 찾지 못했습니다.",
    "The game is missing some functions needed for SD card access.": "게임에 SD 카드 접근에 필요한 기능이 일부 없습니다.",
    "RiftWii couldn't connect one of the game's file functions to the SD card.": "RiftWii가 게임의 파일 기능 중 하나를 SD 카드에 연결하지 못했습니다.",
    "A test switch turned off SD card access for packs.": "테스트 설정으로 팩의 SD 카드 접근이 꺼졌습니다.",
})
FR.update({
    "This pack can't save to the SD card": "Le pack ne peut pas écrire sur la carte SD",
    "Mods that keep files on the SD card, like Pulsar packs, won't find or save their settings, ghosts or leaderboards this time. Your files on the SD card are safe.": "Les mods qui utilisent la carte SD, comme les packs Pulsar, ne pourront pas lire ni enregistrer leurs réglages, fantômes ou classements cette fois. Vos fichiers sur la carte SD sont en sécurité.",
    "RiftWii couldn't connect the pack's program to the SD card.": "RiftWii n'a pas pu relier le programme du pack à la carte SD.",
    "The selected code mod uses the SD card directly.": "Le mod de codes choisi utilise directement la carte SD.",
    "RiftWii couldn't open the SD card for the game.": "RiftWii n'a pas pu ouvrir la carte SD pour le jeu.",
    "RiftWii couldn't find the SD card's main folder.": "RiftWii n'a pas trouvé le dossier principal de la carte SD.",
    "RiftWii couldn't find how this game opens files.": "RiftWii n'a pas trouvé comment ce jeu ouvre les fichiers.",
    "The game is missing some functions needed for SD card access.": "Il manque au jeu des fonctions pour accéder à la carte SD.",
    "RiftWii couldn't connect one of the game's file functions to the SD card.": "RiftWii n'a pas pu relier à la carte SD une fonction du jeu qui gère les fichiers.",
    "A test switch turned off SD card access for packs.": "Une option de test a coupé l'accès des packs à la carte SD.",
})


# Clear errors for memory cards, mod preparation and missing d2x.
T.update({
    "Memory card could not be read": (
        "No se pudo leer la tarjeta de memoria",
        "メモリーカードを読み込めません",
        "Não foi possível ler o cartão de memória",
        "Impossibile leggere la scheda di memoria"),
    "RiftWii could not read {1}. The file was not changed. Check the SD card and keep a copy of this file before trying again.": (
        "RiftWii no pudo leer {1}. El archivo no se cambió. Comprueba la tarjeta SD y guarda una copia del archivo antes de volver a intentarlo.",
        "RiftWiiは{1}を読み込めませんでした。ファイルは変更していません。SDカードを確認し、このファイルのコピーを保存してから、もう一度お試しください。",
        "O RiftWii não conseguiu ler {1}. O arquivo não foi alterado. Verifique o cartão SD e guarde uma cópia deste arquivo antes de tentar de novo.",
        "RiftWii non ha potuto leggere {1}. Il file non è stato modificato. Controlla la scheda SD e conserva una copia del file prima di riprovare."),
    "The file was not changed. Check the SD card and keep a copy of this file before trying again.": (
        "El archivo no se cambió. Comprueba la tarjeta SD y guarda una copia del archivo antes de volver a intentarlo.",
        "ファイルは変更していません。SDカードを確認し、このファイルのコピーを保存してから、もう一度お試しください。",
        "O arquivo não foi alterado. Verifique o cartão SD e guarde uma cópia deste arquivo antes de tentar de novo.",
        "Il file non è stato modificato. Controlla la scheda SD e conserva una copia del file prima di riprovare."),
    "Games cannot start": (
        "Los juegos no pueden arrancar",
        "ゲームを起動できません",
        "Os jogos não podem iniciar",
        "Impossibile avviare i giochi"),
    "USB games need d2x cIOS, which is not installed. Install d2x cIOS by following the setup guide at wii.hacks.guide, then try again.": (
        "Los juegos USB necesitan d2x cIOS, que no está instalado. Instala d2x cIOS siguiendo la guía de wii.hacks.guide y vuelve a intentarlo.",
        "USBのゲームにはd2x cIOSが必要ですが、インストールされていません。wii.hacks.guideの設定ガイドに従ってd2x cIOSをインストールしてから、もう一度お試しください。",
        "Jogos USB precisam do d2x cIOS, que não está instalado. Instale o d2x cIOS seguindo o guia em wii.hacks.guide e tente de novo.",
        "I giochi USB richiedono d2x cIOS, che non è installato. Installa d2x cIOS seguendo la guida su wii.hacks.guide, poi riprova."),
    "SD games need d2x cIOS, which is not installed. Install d2x cIOS by following the setup guide at wii.hacks.guide, then try again.": (
        "Los juegos SD necesitan d2x cIOS, que no está instalado. Instala d2x cIOS siguiendo la guía de wii.hacks.guide y vuelve a intentarlo.",
        "SDのゲームにはd2x cIOSが必要ですが、インストールされていません。wii.hacks.guideの設定ガイドに従ってd2x cIOSをインストールしてから、もう一度お試しください。",
        "Jogos SD precisam do d2x cIOS, que não está instalado. Instale o d2x cIOS seguindo o guia em wii.hacks.guide e tente de novo.",
        "I giochi SD richiedono d2x cIOS, che non è installato. Installa d2x cIOS seguendo la guida su wii.hacks.guide, poi riprova."),
    "Mods could not be prepared": (
        "No se pudieron preparar los mods",
        "MODを準備できませんでした",
        "Não foi possível preparar os mods",
        "Impossibile preparare le mod"),
    "{1} needs its mod folder to be {2}.": (
        "{1} necesita que su carpeta de mod sea {2}.",
        "{1}のMODフォルダーは{2}そのものである必要があります。",
        "{1} precisa que a pasta do mod seja {2}.",
        "{1} richiede che la cartella della mod sia {2}."),
    "Required file: {1}": (
        "Archivo necesario: {1}",
        "必要なファイル: {1}",
        "Arquivo necessário: {1}",
        "File richiesto: {1}"),
    "{1} is one folder too deep. Move its contents into {2}.": (
        "{1} está una carpeta demasiado adentro. Mueve su contenido a {2}.",
        "{1}は1つ深すぎるフォルダーです。{1}の中身を{2}に移動してください。",
        "{1} está uma pasta abaixo do esperado. Mova o conteúdo dela para {2}.",
        "{1} è una cartella di troppo. Sposta il suo contenuto in {2}."),
    "Rename {1} to exactly {2}.": (
        "Renombra {1} exactamente como {2}.",
        "{1}の名前を正確に{2}に変更してください。",
        "Renomeie {1} para exatamente {2}.",
        "Rinomina {1} esattamente in {2}."),
    "Move {1} to {2}.": (
        "Mueve {1} a {2}.",
        "{1}を{2}に移動してください。",
        "Mova {1} para {2}.",
        "Sposta {1} in {2}."),
    "Copy the {1} folder from the mod's download so that it is {2} itself.": (
        "Copia la carpeta {1} de la descarga del mod para que quede exactamente en {2}.",
        "ダウンロードしたMODの{1}フォルダーを、{2}そのものになるようにコピーしてください。",
        "Copie a pasta {1} do download do mod para que ela fique exatamente em {2}.",
        "Copia la cartella {1} dal download della mod in modo che sia proprio {2}."),
})
KO.update({
    "Memory card could not be read": "메모리 카드를 읽을 수 없습니다",
    "RiftWii could not read {1}. The file was not changed. Check the SD card and keep a copy of this file before trying again.": "RiftWii가 {1}을 읽지 못했습니다. 파일은 변경되지 않았습니다. SD 카드를 확인하고 이 파일의 사본을 보관한 뒤 다시 시도하세요.",
    "The file was not changed. Check the SD card and keep a copy of this file before trying again.": "파일은 변경되지 않았습니다. SD 카드를 확인하고 이 파일의 사본을 보관한 뒤 다시 시도하세요.",
    "Games cannot start": "게임을 시작할 수 없습니다",
    "USB games need d2x cIOS, which is not installed. Install d2x cIOS by following the setup guide at wii.hacks.guide, then try again.": "USB 게임에는 d2x cIOS가 필요하지만 설치되어 있지 않습니다. wii.hacks.guide의 설치 안내에 따라 d2x cIOS를 설치한 뒤 다시 시도하세요.",
    "SD games need d2x cIOS, which is not installed. Install d2x cIOS by following the setup guide at wii.hacks.guide, then try again.": "SD 게임에는 d2x cIOS가 필요하지만 설치되어 있지 않습니다. wii.hacks.guide의 설치 안내에 따라 d2x cIOS를 설치한 뒤 다시 시도하세요.",
    "Mods could not be prepared": "모드를 준비하지 못했습니다",
    "{1} needs its mod folder to be {2}.": "{1}의 모드 폴더는 {2} 그 자체여야 합니다.",
    "Required file: {1}": "필요한 파일: {1}",
    "{1} is one folder too deep. Move its contents into {2}.": "{1} 폴더가 한 단계 더 깊습니다. {1}의 내용을 {2}로 옮기세요.",
    "Rename {1} to exactly {2}.": "{1}의 이름을 정확히 {2}(으)로 바꾸세요.",
    "Move {1} to {2}.": "{1}을(를) {2}(으)로 옮기세요.",
    "Copy the {1} folder from the mod's download so that it is {2} itself.": "다운로드한 모드의 {1} 폴더가 {2} 자체가 되도록 복사하세요.",
})
FR.update({
    "Memory card could not be read": "Impossible de lire la carte mémoire",
    "RiftWii could not read {1}. The file was not changed. Check the SD card and keep a copy of this file before trying again.": "RiftWii n'a pas pu lire {1}. Le fichier n'a pas été modifié. Vérifiez la carte SD et gardez une copie de ce fichier avant de réessayer.",
    "The file was not changed. Check the SD card and keep a copy of this file before trying again.": "Le fichier n'a pas été modifié. Vérifiez la carte SD et gardez une copie de ce fichier avant de réessayer.",
    "Games cannot start": "Impossible de lancer les jeux",
    "USB games need d2x cIOS, which is not installed. Install d2x cIOS by following the setup guide at wii.hacks.guide, then try again.": "Les jeux USB ont besoin de d2x cIOS, qui n'est pas installé. Installez d2x cIOS en suivant le guide sur wii.hacks.guide, puis réessayez.",
    "SD games need d2x cIOS, which is not installed. Install d2x cIOS by following the setup guide at wii.hacks.guide, then try again.": "Les jeux SD ont besoin de d2x cIOS, qui n'est pas installé. Installez d2x cIOS en suivant le guide sur wii.hacks.guide, puis réessayez.",
    "Mods could not be prepared": "Impossible de préparer les mods",
    "{1} needs its mod folder to be {2}.": "{1} a besoin que son dossier de mod soit {2}.",
    "Required file: {1}": "Fichier nécessaire : {1}",
    "{1} is one folder too deep. Move its contents into {2}.": "{1} est un dossier de trop. Déplacez son contenu dans {2}.",
    "Rename {1} to exactly {2}.": "Renommez {1} exactement en {2}.",
    "Move {1} to {2}.": "Déplacez {1} vers {2}.",
    "Copy the {1} folder from the mod's download so that it is {2} itself.": "Copiez le dossier {1} du téléchargement du mod pour qu'il soit exactement {2}.",
})


# Emulator channel-picture picker.
T.update({
    "Needs the internet": ("Necesita internet", "インターネットが必要です", "Precisa de internet", "Serve internet"),
    "Choose the picture shown in Channels.": ("Elige la imagen que se muestra en Canales.", "チャンネルに表示する画像を選びます。", "Escolha a imagem mostrada em Canais.", "Scegli l'immagine mostrata nei Canali."),
    "Back to automatic": ("Volver a automático", "自動に戻す", "Voltar ao automático", "Torna ad automatico"),
    "Title screen": ("Pantalla de título", "タイトル画面", "Tela de título", "Schermata del titolo"),
    "Screenshot": ("Captura de pantalla", "ゲーム画面", "Captura de tela", "Schermata di gioco"),
    "Box art": ("Carátula", "パッケージ画像", "Capa", "Copertina"),
    "SteamGridDB": ("SteamGridDB", "SteamGridDB", "SteamGridDB", "SteamGridDB"),
    "Connect the Wii to the internet, then turn on {1} in {2} > {3}.": (
        "Conecta la Wii a internet y activa {1} en {2} > {3}.",
        "Wiiをインターネットに接続し、{2} > {3}で「{1}」をオンにしてください。",
        "Conecte o Wii à internet e ative {1} em {2} > {3}.",
        "Collega il Wii a internet, poi attiva {1} in {2} > {3}."),
    "No pictures found.": ("No se encontraron imágenes.", "画像が見つかりません。", "Nenhuma imagem encontrada.", "Nessuna immagine trovata."),
    "Could not load pictures.": ("No se pudieron cargar las imágenes.", "画像を読み込めませんでした。", "Não foi possível carregar as imagens.", "Impossibile caricare le immagini."),
    "Could not load this picture.": ("No se pudo cargar esta imagen.", "この画像を読み込めませんでした。", "Não foi possível carregar esta imagem.", "Impossibile caricare questa immagine."),
    "A picture could not be loaded.": ("No se pudo cargar una imagen.", "画像を読み込めませんでした。", "Uma imagem não pôde ser carregada.", "Impossibile caricare un'immagine."),
    "Not enough memory.": ("No hay memoria suficiente.", "メモリが足りません。", "Memória insuficiente.", "Memoria insufficiente."),
    "Could not save the picture.": ("No se pudo guardar la imagen.", "画像を保存できませんでした。", "Não foi possível salvar a imagem.", "Impossibile salvare l'immagine."),
    "Choose": ("Elegir", "選ぶ", "Escolher", "Scegli"),
    "This picture was added or changed by hand. Delete it and use automatic pictures?": (
        "Esta imagen se añadió o cambió a mano. ¿Borrarla y usar imágenes automáticas?",
        "この画像は手動で追加または変更されています。削除して自動の画像を使いますか？",
        "Esta imagem foi adicionada ou alterada à mão. Apagar e usar imagens automáticas?",
        "Questa immagine è stata aggiunta o modificata a mano. Eliminarla e usare immagini automatiche?"),
    "This picture was added or changed by hand. Replace it with the one you picked?": (
        "Esta imagen se añadió o cambió a mano. ¿Reemplazarla por la que elegiste?",
        "この画像は手動で追加または変更されています。選んだ画像に置き換えますか？",
        "Esta imagem foi adicionada ou alterada à mão. Substituir pela que você escolheu?",
        "Questa immagine è stata aggiunta o modificata a mano. Sostituirla con quella scelta?"),
    "Replace": ("Reemplazar", "置き換える", "Substituir", "Sostituisci"),
})
KO.update({
    "Needs the internet": "인터넷이 필요합니다",
    "Choose the picture shown in Channels.": "채널에 표시할 그림을 선택합니다.",
    "Back to automatic": "자동으로 되돌리기",
    "Title screen": "타이틀 화면",
    "Screenshot": "게임 화면",
    "Box art": "표지",
    "SteamGridDB": "SteamGridDB",
    "Connect the Wii to the internet, then turn on {1} in {2} > {3}.": "Wii를 인터넷에 연결한 다음 {2} > {3}에서 {1}를 켜세요.",
    "No pictures found.": "그림을 찾지 못했습니다.",
    "Could not load pictures.": "그림을 불러오지 못했습니다.",
    "Could not load this picture.": "이 그림을 불러오지 못했습니다.",
    "A picture could not be loaded.": "그림 하나를 불러오지 못했습니다.",
    "Not enough memory.": "메모리가 부족합니다.",
    "Could not save the picture.": "그림을 저장하지 못했습니다.",
    "Choose": "선택",
    "This picture was added or changed by hand. Delete it and use automatic pictures?": "이 그림은 직접 추가하거나 변경한 것입니다. 삭제하고 자동 그림을 사용할까요?",
    "This picture was added or changed by hand. Replace it with the one you picked?": "이 그림은 직접 추가하거나 변경한 것입니다. 고른 그림으로 바꿀까요?",
    "Replace": "바꾸기",
})
FR.update({
    "Needs the internet": "Internet nécessaire",
    "Choose the picture shown in Channels.": "Choisissez l'image affichée dans les Chaînes.",
    "Back to automatic": "Revenir au choix automatique",
    "Title screen": "Écran titre",
    "Screenshot": "Capture d’écran",
    "Box art": "Jaquette",
    "SteamGridDB": "SteamGridDB",
    "Connect the Wii to the internet, then turn on {1} in {2} > {3}.": "Connectez la Wii à Internet, puis activez {1} dans {2} > {3}.",
    "No pictures found.": "Aucune image trouvée.",
    "Could not load pictures.": "Impossible de charger les images.",
    "Could not load this picture.": "Impossible de charger cette image.",
    "A picture could not be loaded.": "Une image n'a pas pu être chargée.",
    "Not enough memory.": "Mémoire insuffisante.",
    "Could not save the picture.": "Impossible d'enregistrer l'image.",
    "Choose": "Choisir",
    "This picture was added or changed by hand. Delete it and use automatic pictures?": "Cette image a été ajoutée ou modifiée à la main. La supprimer et utiliser les images automatiques ?",
    "This picture was added or changed by hand. Replace it with the one you picked?": "Cette image a été ajoutée ou modifiée à la main. La remplacer par celle que vous avez choisie ?",
    "Replace": "Remplacer",
})


# ux-game-page: Save location chooser, per-game defaults reset, About controllers.
T.update({
    "Save location": (
        "Dónde van las partidas",
        "セーブの場所",
        "Local dos saves",
        "Posizione salvataggi"),
    "Changing this never moves or deletes saves already made.": (
        "Cambiar esto nunca mueve ni borra las partidas que ya tienes.",
        "ここを変えても、作ったセーブが移動したり消えたりすることはありません。",
        "Mudar isto nunca move nem apaga saves já feitos.",
        "Cambiare questa scelta non sposta né elimina mai i salvataggi esistenti."),
    "In use": ("En uso", "使用中", "Em uso", "In uso"),
    "Use default options for this game": (
        "Usar lo de Ajustes en este juego",
        "このゲームは設定に合わせる",
        "Usar opções padrão para este jogo",
        "Usa le opzioni predefinite per questo gioco"),
    "Needed: {1}": (
        "Necesarios: {1}",
        "必要: {1}",
        "Precisa de: {1}",
        "Necessario: {1}"),
    "Also works with: {1}": (
        "También funciona con: {1}",
        "使えるもの: {1}",
        "Também funciona com: {1}",
        "Funziona anche con: {1}"),
    "Up and Down scroll": (
        "Arriba y Abajo desplazan el texto",
        "上下でスクロール",
        "Cima e Baixo rolam o texto",
        "Su e Giù scorrono il testo"),
    "Up and Down scroll the story": (
        "Arriba y Abajo mueven la historia",
        "上下でストーリーをスクロール",
        "Cima e Baixo rolam a história",
        "Su e Giù scorrono la storia"),
    "Controllers and story": (
        "Mandos e historia",
        "コントローラーとストーリー",
        "Controles e história",
        "Controller e storia"),
})
KO.update({
    "Save location": "저장 위치",
    "Changing this never moves or deletes saves already made.": "이것을 바꿔도 이미 만든 저장은 옮겨지거나 지워지지 않습니다.",
    "In use": "사용 중",
    "Use default options for this game": "이 게임 기본 설정 사용",
    "Needed: {1}": "필요: {1}",
    "Also works with: {1}": "같이 사용 가능: {1}",
    "Up and Down scroll": "위 아래로 넘기기",
    "Up and Down scroll the story": "위 아래로 이야기 넘기기",
    "Controllers and story": "컨트롤러와 이야기",
})
FR.update({
    "Save location": "Emplacement des sauvegardes",
    "Changing this never moves or deletes saves already made.": "Changer ceci ne déplace ni ne supprime jamais les sauvegardes déjà faites.",
    "In use": "Utilisé",
    "Use default options for this game": "Utiliser les réglages par défaut pour ce jeu",
    "Needed: {1}": "Nécessaire : {1}",
    "Also works with: {1}": "Fonctionne aussi avec : {1}",
    "Up and Down scroll": "Haut et Bas font défiler le texte",
    "Up and Down scroll the story": "Haut et Bas font défiler l’histoire",
    "Controllers and story": "Manettes et histoire",
})


# Drop-and-play WiiWare WAD folders.
T.update({
    "Some WAD files could not be read. Check sd:/riftwii/session.log for the file names and reasons.": (
        "No se pudieron leer algunos WAD. Consulta los nombres y motivos en sd:/riftwii/session.log.",
        "一部のWADを読み込めませんでした。ファイル名と理由はsd:/riftwii/session.logで確認できます。",
        "Alguns WADs não puderam ser lidos. Os nomes e motivos estão em sd:/riftwii/session.log.",
        "Impossibile leggere alcuni WAD. Nomi e motivi sono in sd:/riftwii/session.log."),
    "The WAD is prepared on first play. Saves stay in {1} on the SD card.": (
        "El WAD se prepara al jugar por primera vez. Las partidas quedan en {1} en la tarjeta SD.",
        "初めて遊ぶ時にWADを準備します。セーブはSDカードの{1}に保存します。",
        "O WAD é preparado na primeira vez que jogar. Os saves ficam em {1} no cartão SD.",
        "Il WAD viene preparato al primo avvio. I salvataggi restano in {1} sulla scheda SD."),
    "Getting the game ready": (
        "Preparando el juego", "ゲームを準備中", "Preparando o jogo", "Preparazione del gioco"),
    "Getting {1} ready, first time only": (
        "Preparando {1}, solo la primera vez", "{1}を準備中 (初回のみ)",
        "Preparando {1}, só na primeira vez", "Preparazione di {1}, solo al primo avvio"),
    "The game could not be prepared": (
        "No se pudo preparar el juego", "ゲームを準備できませんでした",
        "Não foi possível preparar o jogo", "Impossibile preparare il gioco"),
    "The WAD may be damaged, or the SD card may be full or locked. Check the file and free space, then try again. Details are in sd:/riftwii/session.log.": (
        "El WAD puede estar dañado, o la tarjeta SD llena o bloqueada. Revisa el archivo y el espacio libre e inténtalo de nuevo. Detalles en sd:/riftwii/session.log.",
        "WADの破損、SDカードの空き容量やロックを確認して、もう一度お試しください。詳細はsd:/riftwii/session.logにあります。",
        "O WAD pode estar danificado, ou o cartão SD cheio ou travado. Confira o arquivo e o espaço livre e tente de novo. Detalhes em sd:/riftwii/session.log.",
        "Il WAD potrebbe essere danneggiato o la scheda SD piena o bloccata. Controlla il file e lo spazio libero e riprova. Dettagli in sd:/riftwii/session.log."),
})
KO.update({
    "The WAD is prepared on first play. Saves stay in {1} on the SD card.": "처음 실행할 때 WAD를 준비합니다. 저장 데이터는 SD 카드의 {1}에 보관됩니다.",
    "Some WAD files could not be read. Check sd:/riftwii/session.log for the file names and reasons.": "일부 WAD 파일을 읽지 못했습니다. 파일 이름과 이유는 sd:/riftwii/session.log에서 확인하세요.",
    "Getting the game ready": "게임 준비 중",
    "Getting {1} ready, first time only": "{1} 준비 중, 처음 한 번만",
    "The game could not be prepared": "게임을 준비하지 못했습니다",
    "The WAD may be damaged, or the SD card may be full or locked. Check the file and free space, then try again. Details are in sd:/riftwii/session.log.": "WAD가 손상되었거나 SD 카드가 가득 찼거나 잠겨 있을 수 있습니다. 파일과 여유 공간을 확인하고 다시 시도하세요. 자세한 내용은 sd:/riftwii/session.log에 있습니다.",
})
FR.update({
    "The WAD is prepared on first play. Saves stay in {1} on the SD card.": "Le WAD est préparé au premier lancement. Les sauvegardes restent dans {1} sur la carte SD.",
    "Some WAD files could not be read. Check sd:/riftwii/session.log for the file names and reasons.": "Certains WAD n’ont pas pu être lus. Consultez sd:/riftwii/session.log pour les noms et les raisons.",
    "Getting the game ready": "Préparation du jeu",
    "Getting {1} ready, first time only": "Préparation de {1}, au premier lancement seulement",
    "The game could not be prepared": "Le jeu n’a pas pu être préparé",
    "The WAD may be damaged, or the SD card may be full or locked. Check the file and free space, then try again. Details are in sd:/riftwii/session.log.": "Le WAD est peut-être endommagé, ou la carte SD pleine ou verrouillée. Vérifiez le fichier et l’espace libre, puis réessayez. Détails dans sd:/riftwii/session.log.",
})


# The GameCube Broadband Adapter's behavior reference (docs/GCNET.md),
# shown with the other credits.
T.update({
    "Dolphin and libogc // how the GameCube Broadband Adapter behaves, for LAN play; read as documentation, no code copied.": (
        "Dolphin y libogc // cómo funciona el Adaptador de banda ancha de GameCube, para el juego en LAN; consultados como documentación, no se copió código.",
        "Dolphinとlibogc // ゲームキューブのブロードバンドアダプタの動きを、LAN対戦のために参照しました。資料として読んだだけで、コードはコピーしていません。",
        "Dolphin e libogc // como funciona o Adaptador de banda larga do GameCube, para jogar em LAN; consultados como documentação, nenhum código foi copiado.",
        "Dolphin e libogc // come funziona l'Adattatore banda larga del GameCube, per il gioco in LAN; consultati come documentazione, nessun codice copiato.",
    ),
})
KO.update({
    "Dolphin and libogc // how the GameCube Broadband Adapter behaves, for LAN play; read as documentation, no code copied.": "Dolphin과 libogc // LAN 플레이를 위해 게임큐브 브로드밴드 어댑터의 동작을 문서로 참고했습니다. 코드는 복사하지 않았습니다.",
})
FR.update({
    "Dolphin and libogc // how the GameCube Broadband Adapter behaves, for LAN play; read as documentation, no code copied.": "Dolphin et libogc // fonctionnement de l'Adaptateur haut débit de la GameCube, pour le jeu en LAN ; consultés comme documentation, aucun code copié.",
})

# The ES fallback's behavior reference, shown with the other credits.
T.update({
    "Dolphin's ES service (GPL-2.0-or-later) and wiibrew // read-only WAD title-key decryption through IOS, read as documentation; no code or key bytes copied.": (
        "Servicio ES de Dolphin (GPL-2.0-or-later) y wiibrew // cómo leer la clave de título de un WAD mediante IOS sin escribir en la consola. Consultados como documentación; no se copió código ni claves.",
        "DolphinのESサービス（GPL-2.0-or-later）とwiibrew // 本体に書き込まず、IOSを使ってWADのタイトルキーを読み出すしくみを参照しました。コードやキーの値はコピーしていません。",
        "Serviço ES do Dolphin (GPL-2.0-or-later) e wiibrew // como ler a chave de título de um WAD pelo IOS sem gravar no console. Consultados como documentação; nenhum código ou chave foi copiado.",
        "Servizio ES di Dolphin (GPL-2.0-or-later) e wiibrew // lettura della chiave del titolo di un WAD tramite IOS senza scrivere sulla console. Consultati come documentazione; nessun codice o chiave copiato.",
    ),
})
KO.update({
    "Dolphin's ES service (GPL-2.0-or-later) and wiibrew // read-only WAD title-key decryption through IOS, read as documentation; no code or key bytes copied.": "Dolphin의 ES 서비스(GPL-2.0-or-later)와 wiibrew // 본체에 쓰지 않고 IOS로 WAD 타이틀 키를 읽는 방법을 문서로 참고했습니다. 코드나 키 값은 복사하지 않았습니다.",
})
FR.update({
    "Dolphin's ES service (GPL-2.0-or-later) and wiibrew // read-only WAD title-key decryption through IOS, read as documentation; no code or key bytes copied.": "Service ES de Dolphin (GPL-2.0-or-later) et wiibrew // lecture de la clé de titre d'un WAD par IOS sans écrire sur la console. Consultés comme documentation ; aucun code ni clé copiés.",
})


# Home's category chooser and recovery actions.
T.update({
    "No games here": ("No hay juegos aquí", "ここにゲームはありません", "Nenhum jogo aqui", "Nessun gioco qui"),
    "Show all games": ("Mostrar todos los juegos", "すべてのゲームを表示", "Mostrar todos os jogos", "Mostra tutti i giochi"),
    "Show every drive": ("Mostrar todas las unidades", "すべてのドライブを表示", "Mostrar todas as unidades", "Mostra tutte le unità"),
    "Games from: {1}": ("Juegos de: {1}", "ゲームの場所：{1}", "Jogos de: {1}", "Giochi da: {1}"),
    'No game matches "{1}".': (
        'Ningún juego coincide con "{1}".', '「{1}」に合うゲームはありません。',
        'Nenhum jogo corresponde a "{1}".', 'Nessun gioco corrisponde a "{1}".'),
    "No games with mods were found.": (
        "No se encontraron juegos con mods.", "MODがあるゲームは見つかりませんでした。",
        "Nenhum jogo com mods foi encontrado.", "Nessun gioco con mod trovato."),
    "No homebrew apps were found in sd:/apps.": (
        "No se encontraron aplicaciones homebrew en sd:/apps.", "sd:/appsに自作ソフトが見つかりませんでした。",
        "Nenhum aplicativo homebrew foi encontrado em sd:/apps.", "Nessuna app homebrew trovata in sd:/apps."),
    "No emulator games were found.": (
        "No se encontraron juegos de emuladores.", "エミュレータのゲームは見つかりませんでした。",
        "Nenhum jogo de emulador foi encontrado.", "Nessun gioco per emulatori trovato."),
    "No games here have been played from RiftWii yet.": (
        "Aún no has jugado a estos juegos desde RiftWii.", "ここのゲームはまだRiftWiiで遊んでいません。",
        "Nenhum jogo daqui foi jogado pelo RiftWii ainda.", "Nessun gioco qui è stato ancora giocato da RiftWii."),
    "Mark a game as a favourite on its page.": (
        "Marca un juego como favorito en su página.", "ゲームのページでお気に入りにしてください。",
        "Marque um jogo como favorito na página dele.", "Segna un gioco come preferito nella sua pagina."),
})
KO.update({
    "No games here": "여기에 게임이 없습니다",
    "Show all games": "모든 게임 표시",
    "Show every drive": "모든 드라이브 표시",
    "Games from: {1}": "게임 위치: {1}",
    'No game matches "{1}".': '"{1}"에 맞는 게임이 없습니다.',
    "No games with mods were found.": "모드가 있는 게임을 찾지 못했습니다.",
    "No homebrew apps were found in sd:/apps.": "sd:/apps에서 홈브류 앱을 찾지 못했습니다.",
    "No emulator games were found.": "에뮬레이터 게임을 찾지 못했습니다.",
    "No games here have been played from RiftWii yet.": "이곳의 게임은 아직 RiftWii에서 플레이하지 않았습니다.",
    "Mark a game as a favourite on its page.": "게임 페이지에서 즐겨찾기로 표시하세요.",
})
FR.update({
    "No games here": "Aucun jeu ici",
    "Show all games": "Afficher tous les jeux",
    "Show every drive": "Afficher tous les supports",
    "Games from: {1}": "Jeux de : {1}",
    'No game matches "{1}".': 'Aucun jeu ne correspond à « {1} ».',
    "No games with mods were found.": "Aucun jeu avec des mods trouvé.",
    "No homebrew apps were found in sd:/apps.": "Aucune appli homebrew trouvée dans sd:/apps.",
    "No emulator games were found.": "Aucun jeu pour émulateur trouvé.",
    "No games here have been played from RiftWii yet.": "Aucun jeu ici n'a encore été lancé depuis RiftWii.",
    "Mark a game as a favourite on its page.": "Marquez un jeu comme favori sur sa page.",
})

# Home's Show choices for one console's games.
T.update({
    "Wii games": ("Juegos de Wii", "Wiiのゲーム", "Jogos de Wii", "Giochi Wii"),
    "GameCube games": ("Juegos de GameCube", "ゲームキューブのゲーム", "Jogos de GameCube", "Giochi GameCube"),
    "Wii": ("Wii", "Wii", "Wii", "Wii"),
    "No Wii games were found.": (
        "No se encontraron juegos de Wii.", "Wiiのゲームは見つかりませんでした。",
        "Nenhum jogo de Wii foi encontrado.", "Nessun gioco Wii trovato."),
    "No GameCube games were found.": (
        "No se encontraron juegos de GameCube.", "ゲームキューブのゲームは見つかりませんでした。",
        "Nenhum jogo de GameCube foi encontrado.", "Nessun gioco GameCube trovato."),
})
KO.update({
    "Wii games": "Wii 게임",
    "GameCube games": "게임큐브 게임",
    "Wii": "Wii",
    "No Wii games were found.": "Wii 게임을 찾지 못했습니다.",
    "No GameCube games were found.": "게임큐브 게임을 찾지 못했습니다.",
})
FR.update({
    "Wii games": "Jeux Wii",
    "GameCube games": "Jeux GameCube",
    "Wii": "Wii",
    "No Wii games were found.": "Aucun jeu Wii trouvé.",
    "No GameCube games were found.": "Aucun jeu GameCube trouvé.",
})


# Clearer help, complete menu paths and setting names.
T.update({
    "Downloads": (
        "Descargas",
        "ダウンロード",
        "Downloads",
        "Download"),
    "Back up GameCube saves": (
        "Copiar partidas de GameCube",
        "GameCubeセーブのバックアップ",
        "Backup dos saves de GameCube",
        "Backup salvataggi GameCube"),
    "Copy the mod pack to the top of the SD card or USB drive as it came. Its XML goes in riivolution; keep the other folders where the pack puts them. Pick a game, open Mods, switch a pack on and choose its options. Press B to go back to the game's page, where Play (or +) plays the game with them.": (
        "Copia el pack de mods en la raíz de la tarjeta SD o unidad USB tal como viene. Su XML va en riivolution; deja las otras carpetas donde las trae el pack. Elige un juego, abre Mods, activa un pack y elige sus opciones. Pulsa B para volver a la página del juego, donde Jugar (o +) lo inicia con ellas.",
        "MODパックをそのままSDカードかUSBドライブの一番上にコピーします。XMLはriivolutionに置き、他のフォルダもパックのままにします。ゲームを選び、MODを開き、パックをオンにして設定を選びます。Bでゲームのページに戻り、「遊ぶ」（または+）でその設定で遊べます。",
        "Copie o pack de mods para a raiz do cartão SD ou do USB como ele veio. O XML vai em riivolution; mantenha as outras pastas onde o pack as coloca. Escolha um jogo, abra Mods, ative um pack e escolha suas opções. Aperte B para voltar à página do jogo, onde Jogar (ou +) inicia o jogo com elas.",
        "Copia il pacchetto di mod nella radice della scheda SD o unità USB così com'è. Il suo XML va in riivolution; lascia le altre cartelle dove le mette il pacchetto. Scegli un gioco, apri Mod, attiva un pacchetto e scegli le opzioni. Premi B per tornare alla pagina del gioco, dove Gioca (o +) lo avvia con esse."),
    "Downloads are off. Turn on Settings > Online > Downloads first.": (
        "Las descargas están desactivadas. Activa primero Ajustes > En línea > Descargas.",
        "ダウンロードがオフです。先に設定 > オンライン > ダウンロードをオンにしてください。",
        "Os downloads estão desativados. Ative primeiro Configurações > Online > Downloads.",
        "I download sono disattivati. Attiva prima Impostazioni > Online > Download."),
    "They come from GameTDB's database of Wii games. Turn on Settings > Online > Downloads to get it.": (
        "Vienen de la base de datos de juegos de Wii de GameTDB. Activa Ajustes > En línea > Descargas para obtenerla.",
        "GameTDBのWiiゲームのデータベースから取得します。設定 > オンライン > ダウンロードをオンにしてください。",
        "Vêm da base de dados de jogos de Wii do GameTDB. Ative Configurações > Online > Downloads para obtê-la.",
        "Provengono dal database dei giochi Wii di GameTDB. Attiva Impostazioni > Online > Download per ottenerlo."),
    "No emulators found. Put an emulator with its RiftWii add-on file in its app folder, or add WiiFlow plugin files. Then use Settings > Drives > Look for games again. See Emulators in the guide on GitHub.": (
        "No se encontraron emuladores. Pon un emulador con su archivo de complemento de RiftWii en su carpeta de aplicación, o añade archivos de plugins de WiiFlow. Luego usa Ajustes > Unidades > Buscar juegos de nuevo. Consulta Emuladores en la guía de GitHub.",
        "エミュレータがありません。アプリのフォルダにエミュレータとRiftWiiのアドオンファイルを置くか、WiiFlowのプラグインファイルを追加してください。その後、設定 > ドライブ > ゲームをもう一度探すを選びます。GitHubのガイドのエミュレータの説明も見てください。",
        "Nenhum emulador encontrado. Coloque um emulador com seu arquivo de complemento do RiftWii na pasta do aplicativo, ou adicione arquivos de plugins do WiiFlow. Depois use Configurações > Unidades > Procurar jogos de novo. Veja Emuladores no guia do GitHub.",
        "Nessun emulatore trovato. Metti un emulatore con il suo file aggiuntivo RiftWii nella cartella dell'app, oppure aggiungi i file dei plugin WiiFlow. Poi usa Impostazioni > Unità > Cerca di nuovo i giochi. Vedi Emulatori nella guida su GitHub."),
    "Left to the mod": (
        "Lo decide el mod",
        "MODに任せる",
        "Fica a cargo do mod",
        "Lo decide la mod"),
    "Off: no server chosen": (
        "Desactivado: sin servidor",
        "オフ：サーバー未選択",
        "Desligado: sem servidor",
        "Disattivato: nessun server"),
    "Through {1}": (
        "A través de {1}",
        "{1}経由",
        "Pelo {1}",
        "Tramite {1}"),
    "Match the width the game draws.": (
        "Usa el ancho que dibuja el juego.",
        "ゲームが描く幅に合わせます。",
        "Usa a largura que o jogo desenha.",
        "Usa la larghezza disegnata dal gioco."),
    "Use the broadcast-safe width of 704 pixels.": (
        "Usa el ancho de emisión de 704 píxeles.",
        "テレビ用の安全な幅の704ピクセルにします。",
        "Usa a largura de transmissão de 704 pixels.",
        "Usa la larghezza televisiva di 704 pixel."),
    "Fill the screen from side to side.": (
        "Llena la pantalla de lado a lado.",
        "画面の左右いっぱいに表示します。",
        "Preenche a tela de um lado ao outro.",
        "Riempie lo schermo da un lato all'altro."),
    "Keep the game's own picture width.": (
        "Mantiene el ancho de imagen del juego.",
        "ゲーム本来の画面の幅を保ちます。",
        "Mantém a largura de imagem do próprio jogo.",
        "Mantiene la larghezza originale del gioco."),
    "No games found yet. The SD card is not searched (Settings > Drives > Games on the SD card). Put your games (WBFS, ISO or RVZ) in wbfs or games on the USB drive, then use Settings > Drives > Look for games again.": (
        "Aún no se encontraron juegos. No se busca en la tarjeta SD (Ajustes > Unidades > Juegos en la tarjeta SD). Pon tus juegos (WBFS, ISO o RVZ) en wbfs o games en el USB y usa Ajustes > Unidades > Buscar juegos de nuevo.",
        "ゲームがまだありません。SDカードは検索しません（設定 > ドライブ > SDカードのゲーム）。ゲーム（WBFS、ISO、RVZ）をUSBドライブのwbfsかgamesに置き、設定 > ドライブ > ゲームをもう一度探すを選びます。",
        "Nenhum jogo encontrado ainda. O cartão SD não é pesquisado (Configurações > Unidades > Jogos no cartão SD). Ponha os jogos (WBFS, ISO ou RVZ) em wbfs ou games no USB e use Configurações > Unidades > Procurar jogos de novo.",
        "Nessun gioco trovato. La scheda SD non viene cercata (Impostazioni > Unità > Giochi sulla scheda SD). Metti i giochi (WBFS, ISO o RVZ) in wbfs o games sull'USB, poi usa Impostazioni > Unità > Cerca di nuovo i giochi."),
    "No games found yet. Put your games (WBFS, ISO or RVZ) in a folder named wbfs or games at the top of the SD card or USB drive, then use Settings > Drives > Look for games again.": (
        "Aún no se encontraron juegos. Pon tus juegos (WBFS, ISO o RVZ) en una carpeta wbfs o games en la raíz de la tarjeta SD o USB y usa Ajustes > Unidades > Buscar juegos de nuevo.",
        "ゲームがまだありません。ゲーム（WBFS、ISO、RVZ）をSDカードかUSBドライブの一番上のwbfsかgamesフォルダに置き、設定 > ドライブ > ゲームをもう一度探すを選びます。",
        "Nenhum jogo encontrado ainda. Ponha os jogos (WBFS, ISO ou RVZ) numa pasta wbfs ou games na raiz do cartão SD ou do USB e use Configurações > Unidades > Procurar jogos de novo.",
        "Nessun gioco trovato. Metti i giochi (WBFS, ISO o RVZ) in una cartella wbfs o games nella radice della scheda SD o USB, poi usa Impostazioni > Unità > Cerca di nuovo i giochi."),
    "Settings has the video, language, online and update options. For more help, see the guide on RiftWii's GitHub page or join the Discord. Settings > Help > Tutorial shows this tour again.": (
        "En los ajustes están las opciones de vídeo, idioma, juego en línea y actualizaciones. Para más ayuda, mira la guía en la página de GitHub de RiftWii o únete al Discord. Ajustes > Ayuda > Tutorial muestra este recorrido otra vez.",
        "設定には、映像、言語、オンライン、アップデートの設定があります。くわしくはRiftWiiのGitHubページのガイドか、Discordを見てください。設定 > ヘルプ > チュートリアル でこのガイドをもう一度見られます。",
        "As configurações têm as opções de vídeo, idioma, jogo online e atualizações. Para mais ajuda, veja o guia na página do RiftWii no GitHub ou entre no Discord. Configurações > Ajuda > Tutorial mostra este tour de novo.",
        "Nelle impostazioni ci sono le opzioni di video, lingua, gioco online e aggiornamenti. Per altro aiuto, leggi la guida sulla pagina GitHub di RiftWii o entra nel Discord. Impostazioni > Aiuto > Tutorial mostra di nuovo questa guida."),
    "You can bring it back any time in Settings > Home > Disc Channel.": (
        "Puedes volver a mostrarlo cuando quieras en Ajustes > Inicio > Canal Disco.",
        "設定 > ホーム > ディスクドライブチャンネル でいつでも戻せます。",
        "Você pode trazê-lo de volta quando quiser em Configurações > Início > Canal Disco.",
        "Puoi riaverlo quando vuoi in Impostazioni > Home > Canale Disco."),
    "Home is in your own order now. Settings > Home > Home order puts it back A to Z.": (
        "Inicio está ahora en tu propio orden. Ajustes > Inicio > Orden de Inicio lo vuelve a poner de la A a la Z.",
        "ホームは自分の並び順になりました。設定 > ホーム > ホームの並び順でA〜Z順に戻せます。",
        "O Início está agora na sua própria ordem. Configurações > Início > Ordem do Início volta para de A a Z.",
        "La Home è ora nel tuo ordine. Impostazioni > Home > Ordine della Home la rimette dalla A alla Z."),
    "{1} is installed. Pick it in Settings > Menu > Theme to use it. Press A to delete it.": (
        "{1} está instalado. Elígelo en Ajustes > Menú > Tema para usarlo. Pulsa A para borrarlo.",
        "{1}はインストール済みです。使うには設定 > メニュー > テーマで選んでください。Aで削除します。",
        "{1} está instalado. Escolha em Configurações > Menu > Tema para usá-lo. Aperte A para apagá-lo.",
        "{1} è installato. Sceglilo in Impostazioni > Menu > Tema per usarlo. Premi A per eliminarlo."),
    "Press A to download {1} into sd:/riftwii/themes. Nothing changes until you pick it in Settings > Menu > Theme.": (
        "Pulsa A para descargar {1} en sd:/riftwii/themes. Nada cambia hasta que lo elijas en Ajustes > Menú > Tema.",
        "Aで{1}をsd:/riftwii/themesにダウンロードします。設定 > メニュー > テーマで選ぶまで何も変わりません。",
        "Aperte A para baixar {1} em sd:/riftwii/themes. Nada muda até você escolhê-lo em Configurações > Menu > Tema.",
        "Premi A per scaricare {1} in sd:/riftwii/themes. Non cambia nulla finché non lo scegli in Impostazioni > Menu > Tema."),
    "{1} is installed. Pick it in Settings > Menu > Theme to use it.": (
        "{1} está instalado. Elígelo en Ajustes > Menú > Tema para usarlo.",
        "{1}をインストールしました。使うには設定 > メニュー > テーマで選んでください。",
        "{1} está instalado. Escolha em Configurações > Menu > Tema para usá-lo.",
        "{1} è installato. Sceglilo in Impostazioni > Menu > Tema per usarlo."),
})

KO.update({
    "Downloads": "다운로드",
    "Back up GameCube saves": "GameCube 저장 데이터 백업",
    "Copy the mod pack to the top of the SD card or USB drive as it came. Its XML goes in riivolution; keep the other folders where the pack puts them. Pick a game, open Mods, switch a pack on and choose its options. Press B to go back to the game's page, where Play (or +) plays the game with them.": "모드 팩을 받은 그대로 SD 카드나 USB 드라이브의 최상위에 복사하세요. XML은 riivolution에 넣고 다른 폴더는 팩의 배치를 유지하세요. 게임을 고르고 MOD를 열어 팩을 켠 뒤 옵션을 고르세요. B로 게임 페이지로 돌아가 플레이(또는 +)를 누르면 선택한 모드와 함께 게임을 시작합니다.",
    "Downloads are off. Turn on Settings > Online > Downloads first.": "다운로드가 꺼져 있습니다. 먼저 설정 > 온라인 > 다운로드를 켜세요.",
    "They come from GameTDB's database of Wii games. Turn on Settings > Online > Downloads to get it.": "GameTDB의 Wii 게임 데이터베이스에서 가져옵니다. 설정 > 온라인 > 다운로드를 켜세요.",
    "No emulators found. Put an emulator with its RiftWii add-on file in its app folder, or add WiiFlow plugin files. Then use Settings > Drives > Look for games again. See Emulators in the guide on GitHub.": "에뮬레이터가 없습니다. 앱 폴더에 에뮬레이터와 RiftWii 추가 기능 파일을 넣거나 WiiFlow 플러그인 파일을 추가하세요. 그런 다음 설정 > 드라이브 > 다시 게임을 찾아보기를 선택하세요. GitHub 가이드의 에뮬레이터 항목을 참고하세요.",
    "Left to the mod": "모드에 맡김",
    "Off: no server chosen": "꺼짐: 서버 선택 안 됨",
    "Through {1}": "{1} 이용",
    "Match the width the game draws.": "게임이 그리는 화면 너비에 맞춥니다.",
    "Use the broadcast-safe width of 704 pixels.": "방송용 안전 너비인 704픽셀을 사용합니다.",
    "Fill the screen from side to side.": "화면을 좌우 끝까지 채웁니다.",
    "Keep the game's own picture width.": "게임의 원래 화면 너비를 유지합니다.",
    "No games found yet. The SD card is not searched (Settings > Drives > Games on the SD card). Put your games (WBFS, ISO or RVZ) in wbfs or games on the USB drive, then use Settings > Drives > Look for games again.": "아직 게임이 없습니다. SD 카드는 검색하지 않습니다(설정 > 드라이브 > SD 카드의 게임). USB의 wbfs 또는 games에 게임(WBFS, ISO, RVZ)을 넣고 설정 > 드라이브 > 다시 게임을 찾아보기를 선택하세요.",
    "No games found yet. Put your games (WBFS, ISO or RVZ) in a folder named wbfs or games at the top of the SD card or USB drive, then use Settings > Drives > Look for games again.": "아직 게임이 없습니다. SD 카드나 USB의 최상위 wbfs 또는 games 폴더에 게임(WBFS, ISO, RVZ)을 넣고 설정 > 드라이브 > 다시 게임을 찾아보기를 선택하세요.",
    "Settings has the video, language, online and update options. For more help, see the guide on RiftWii's GitHub page or join the Discord. Settings > Help > Tutorial shows this tour again.": "설정 메뉴에는 비디오, 언어, 온라인, 업데이트 관련 옵션이 있습니다. 더 자세한 내용은 RiftWii GitHub 페이지의 가이드를 참조하거나 Discord에 참여해 확인하세요. '설정 > 도움말 > 자습서'를 선택하면 이 안내를 다시 볼 수 있습니다.",
    "You can bring it back any time in Settings > Home > Disc Channel.": "언제든지 설정 > 홈 > 디스크 채널에서 다시 표시할 수 있습니다.",
    "Home is in your own order now. Settings > Home > Home order puts it back A to Z.": "이제 홈이 내 순서로 정렬됩니다. '설정 > 홈 > 홈 정렬 순서'에서 가나다순으로 되돌릴 수 있습니다.",
    "{1} is installed. Pick it in Settings > Menu > Theme to use it. Press A to delete it.": "{1}이(가) 설치되어 있습니다. 사용하려면 설정 > 메뉴 > 테마에서 고르세요. A를 누르면 삭제합니다.",
    "Press A to download {1} into sd:/riftwii/themes. Nothing changes until you pick it in Settings > Menu > Theme.": "A를 누르면 {1}을(를) sd:/riftwii/themes에 받습니다. 설정 > 메뉴 > 테마에서 고르기 전에는 아무것도 바뀌지 않습니다.",
    "{1} is installed. Pick it in Settings > Menu > Theme to use it.": "{1}이(가) 설치되었습니다. 사용하려면 설정 > 메뉴 > 테마에서 고르세요.",
})

FR.update({
    "Downloads": "Téléchargements",
    "Back up GameCube saves": "Sauvegarder les parties GameCube",
    "Copy the mod pack to the top of the SD card or USB drive as it came. Its XML goes in riivolution; keep the other folders where the pack puts them. Pick a game, open Mods, switch a pack on and choose its options. Press B to go back to the game's page, where Play (or +) plays the game with them.": "Copiez le pack de mods à la racine de la carte SD ou du disque USB tel qu'il est fourni. Son XML va dans riivolution ; gardez les autres dossiers à leur place. Choisissez un jeu, ouvrez Mods, activez un pack et choisissez ses options. Appuyez sur B pour revenir à la page du jeu, où Jouer (ou +) le lance avec celles-ci.",
    "Downloads are off. Turn on Settings > Online > Downloads first.": "Les téléchargements sont désactivés. Activez d'abord Paramètres > En ligne > Téléchargements.",
    "They come from GameTDB's database of Wii games. Turn on Settings > Online > Downloads to get it.": "Elles viennent de la base des jeux Wii de GameTDB. Activez Paramètres > En ligne > Téléchargements pour l'obtenir.",
    "No emulators found. Put an emulator with its RiftWii add-on file in its app folder, or add WiiFlow plugin files. Then use Settings > Drives > Look for games again. See Emulators in the guide on GitHub.": "Aucun émulateur trouvé. Placez un émulateur avec son fichier d'extension RiftWii dans son dossier d'application, ou ajoutez des fichiers de plugins WiiFlow. Puis utilisez Paramètres > Supports > Rechercher à nouveau les jeux. Consultez Émulateurs dans le guide GitHub.",
    "Left to the mod": "Laissé au mod",
    "Off: no server chosen": "Désactivé : aucun serveur choisi",
    "Through {1}": "Via {1}",
    "Match the width the game draws.": "Utilise la largeur dessinée par le jeu.",
    "Use the broadcast-safe width of 704 pixels.": "Utilise la largeur TV de 704 pixels.",
    "Fill the screen from side to side.": "Remplit l'écran d'un bord à l'autre.",
    "Keep the game's own picture width.": "Garde la largeur d'image d'origine du jeu.",
    "No games found yet. The SD card is not searched (Settings > Drives > Games on the SD card). Put your games (WBFS, ISO or RVZ) in wbfs or games on the USB drive, then use Settings > Drives > Look for games again.": "Aucun jeu trouvé. La carte SD n'est pas parcourue (Paramètres > Supports > Jeux sur la carte SD). Placez vos jeux (WBFS, ISO ou RVZ) dans wbfs ou games sur le disque USB, puis utilisez Paramètres > Supports > Rechercher à nouveau les jeux.",
    "No games found yet. Put your games (WBFS, ISO or RVZ) in a folder named wbfs or games at the top of the SD card or USB drive, then use Settings > Drives > Look for games again.": "Aucun jeu trouvé. Placez vos jeux (WBFS, ISO ou RVZ) dans un dossier wbfs ou games à la racine de la carte SD ou du disque USB, puis utilisez Paramètres > Supports > Rechercher à nouveau les jeux.",
    "Settings has the video, language, online and update options. For more help, see the guide on RiftWii's GitHub page or join the Discord. Settings > Help > Tutorial shows this tour again.": "Les paramètres contiennent les options vidéo, de langue, en ligne et de mise à jour. Pour plus d'aide, consultez le guide GitHub de RiftWii ou le Discord. Paramètres > Aide > Tutoriel réaffiche ce guide.",
    "You can bring it back any time in Settings > Home > Disc Channel.": "Vous pouvez la réafficher à tout moment dans Paramètres > Accueil > Chaîne disques.",
    "Home is in your own order now. Settings > Home > Home order puts it back A to Z.": "L'accueil est maintenant dans votre ordre. Paramètres > Accueil > Ordre de l'accueil le remet de A à Z.",
    "{1} is installed. Pick it in Settings > Menu > Theme to use it. Press A to delete it.": "{1} est installé. Choisissez-le dans Paramètres > Menu > Thème pour l'utiliser. Appuyez sur A pour le supprimer.",
    "Press A to download {1} into sd:/riftwii/themes. Nothing changes until you pick it in Settings > Menu > Theme.": "Appuyez sur A pour télécharger {1} dans sd:/riftwii/themes. Rien ne change tant que vous ne le choisissez pas dans Paramètres > Menu > Thème.",
    "{1} is installed. Pick it in Settings > Menu > Theme to use it.": "{1} est installé. Choisissez-le dans Paramètres > Menu > Thème pour l'utiliser.",
})



# Games with code checks keep their loaded program and data unchanged.
T.update({
    "Not applied": ("No se aplica", "適用しません", "Não aplicado", "Non applicato"),
    "This game checks its own code. Picture, language, region, controller, online and cheat changes stay off so it can start.": (
        "Este juego comprueba su propio código. Para que arranque, no se aplican cambios de imagen, idioma, región, mandos, juego en línea ni trucos.",
        "このゲームは自身のコードを確認します。起動できるように、映像、言語、地域、コントローラー、オンライン、チートの変更を無効にします。",
        "Este jogo verifica o próprio código. Para que ele inicie, mudanças de imagem, idioma, região, controles, jogo online e trapaças ficam desativadas.",
        "Questo gioco controlla il proprio codice. Per avviarlo, le modifiche a immagine, lingua, regione, controller, gioco online e trucchi restano disattivate."),
})
KO.update({
    "Not applied": "적용 안 함",
    "This game checks its own code. Picture, language, region, controller, online and cheat changes stay off so it can start.": "이 게임은 자체 코드를 확인합니다. 시작할 수 있도록 화면, 언어, 지역, 컨트롤러, 온라인 및 치트 변경은 적용하지 않습니다.",
})
FR.update({
    "Not applied": "Non appliqué",
    "This game checks its own code. Picture, language, region, controller, online and cheat changes stay off so it can start.": "Ce jeu vérifie son propre code. Pour qu'il démarre, les modifications d'image, de langue, de région, de manettes, de jeu en ligne et les codes de triche restent désactivés.",
})

# CTGP-R takes precedence: cheats and other mods are locked off while it is on.
T.update({
    "Off (CTGP-R)": ("No (CTGP-R)", "オフ (CTGP-R)", "Desativado (CTGP-R)", "No (CTGP-R)"),
    "Cheats can't be turned on while CTGP-R is enabled. Turn CTGP-R off in Mods to use cheats.": (
        "Los trucos no se pueden activar mientras CTGP-R está activado. Desactiva CTGP-R en Mods para usar trucos.",
        "CTGP-Rが有効の間はチートをオンにできません。チートを使うには、ModでCTGP-Rをオフにしてください。",
        "As trapaças não podem ser ativadas enquanto o CTGP-R estiver ativado. Desative o CTGP-R em Mods para usá-las.",
        "I trucchi non possono essere attivati mentre CTGP-R è attivo. Disattiva CTGP-R in Mod per usarli."),
    "Other mods can't be enabled while CTGP-R is on. Turn CTGP-R off to use them.": (
        "Los demás mods no se pueden activar mientras CTGP-R está activado. Desactiva CTGP-R para usarlos.",
        "CTGP-Rが有効の間は、ほかのModを有効にできません。使うには、CTGP-Rをオフにしてください。",
        "Os outros mods não podem ser ativados enquanto o CTGP-R estiver ativado. Desative o CTGP-R para usá-los.",
        "Gli altri mod non possono essere attivati mentre CTGP-R è attivo. Disattiva CTGP-R per usarli."),
    "CTGP-R is on, so cheats and other mods were turned off. They can't be enabled while it is on.": (
        "CTGP-R está activado, así que los trucos y los demás mods se desactivaron. No se pueden activar mientras CTGP-R esté activado.",
        "CTGP-Rが有効なので、チートとほかのModをオフにしました。CTGP-Rが有効の間はオンにできません。",
        "O CTGP-R está ativado, então as trapaças e os outros mods foram desativados. Eles não podem ser ativados enquanto o CTGP-R estiver ativado.",
        "CTGP-R è attivo, quindi trucchi e altri mod sono stati disattivati. Non possono essere attivati mentre CTGP-R è attivo."),
})
KO.update({
    "Off (CTGP-R)": "끔 (CTGP-R)",
    "Cheats can't be turned on while CTGP-R is enabled. Turn CTGP-R off in Mods to use cheats.": "CTGP-R이 켜져 있는 동안에는 치트를 켤 수 없습니다. 치트를 쓰려면 Mods에서 CTGP-R을 끄세요.",
    "Other mods can't be enabled while CTGP-R is on. Turn CTGP-R off to use them.": "CTGP-R이 켜져 있는 동안에는 다른 모드를 켤 수 없습니다. 쓰려면 CTGP-R을 끄세요.",
    "CTGP-R is on, so cheats and other mods were turned off. They can't be enabled while it is on.": "CTGP-R이 켜져 있어 치트와 다른 모드를 껐습니다. CTGP-R이 켜져 있는 동안에는 켤 수 없습니다.",
})
FR.update({
    "Off (CTGP-R)": "Désactivé (CTGP-R)",
    "Cheats can't be turned on while CTGP-R is enabled. Turn CTGP-R off in Mods to use cheats.": "Les codes de triche ne peuvent pas être activés tant que CTGP-R est activé. Désactivez CTGP-R dans Mods pour les utiliser.",
    "Other mods can't be enabled while CTGP-R is on. Turn CTGP-R off to use them.": "Les autres mods ne peuvent pas être activés tant que CTGP-R est activé. Désactivez CTGP-R pour les utiliser.",
    "CTGP-R is on, so cheats and other mods were turned off. They can't be enabled while it is on.": "CTGP-R est activé : les codes de triche et les autres mods ont été désactivés. Ils ne peuvent pas être activés tant que CTGP-R est activé.",
})

T.update({
    "RiftWii ran out of memory while starting the game. Turn off menu music and try again, or send a problem report.": (
        "RiftWii se quedó sin memoria al iniciar el juego. Desactiva la música del menú e inténtalo de nuevo, o envía un informe del problema.",
        "ゲームを起動中にRiftWiiのメモリが足りなくなりました。メニューの音楽をオフにしてやり直すか、問題のレポートを送ってください。",
        "A memória do RiftWii acabou ao iniciar o jogo. Desative a música do menu e tente de novo, ou envie um relatório do problema.",
        "RiftWii ha esaurito la memoria avviando il gioco. Disattiva la musica del menu e riprova, oppure invia una segnalazione del problema."),
})
KO.update({
    "RiftWii ran out of memory while starting the game. Turn off menu music and try again, or send a problem report.": "게임을 시작하는 동안 RiftWii의 메모리가 부족해졌습니다. 메뉴 음악을 끄고 다시 시도하거나 문제 보고서를 보내 주세요.",
})
FR.update({
    "RiftWii ran out of memory while starting the game. Turn off menu music and try again, or send a problem report.": "RiftWii a manqué de mémoire au démarrage du jeu. Désactivez la musique du menu et réessayez, ou envoyez un rapport de problème.",
})

# Other loaders: choosing an existing card explicitly allows in-place saves.
T.update({
    "Nintendont's card": ('Tarjeta de Nintendont', 'Nintendontのカード', 'Cartão do Nintendont', 'Scheda di Nintendont'),
    "Dolphin's card": ('Tarjeta de Dolphin', 'Dolphinのカード', 'Cartão do Dolphin', 'Scheda di Dolphin'),
    "The selected memory card is missing. Choose another card on the game's page.": ('Falta la tarjeta elegida. Elige otra en la página del juego.', '選んだメモリーカードがありません。ゲームのページで別のカードを選んでください。', 'O cartão escolhido não foi encontrado. Escolha outro na página do jogo.', "La scheda scelta non è presente. Scegline un'altra nella pagina del gioco."),
    'The memory card file could not be read. Nothing was changed.': ('No se pudo leer la tarjeta. No se cambió nada.', 'メモリーカードを読めませんでした。何も変更していません。', 'Não foi possível ler o cartão. Nada foi alterado.', 'Impossibile leggere la scheda. Nessuna modifica eseguita.'),
    'The memory card could not be backed up. The game was not started.': ('No se pudo hacer una copia de la tarjeta. El juego no se inició.', 'メモリーカードをバックアップできませんでした。ゲームは起動していません。', 'Não foi possível copiar o cartão. O jogo não foi iniciado.', 'Impossibile copiare la scheda. Il gioco non è stato avviato.'),
    'This memory card needs a FAT32 drive so the game can save to it.': ('Esta tarjeta necesita una unidad FAT32 para guardar las partidas.', 'このメモリーカードでセーブするにはFAT32のドライブが必要です。', 'Este cartão precisa de uma unidade FAT32 para salvar o jogo.', "Questa scheda richiede un'unità FAT32 per salvare il gioco."),
})
KO.update({
    "Nintendont's card": 'Nintendont 카드',
    "Dolphin's card": 'Dolphin 카드',
    "The selected memory card is missing. Choose another card on the game's page.": '선택한 메모리 카드가 없습니다. 게임 페이지에서 다른 카드를 선택하세요.',
    'The memory card file could not be read. Nothing was changed.': '메모리 카드 파일을 읽을 수 없습니다. 변경된 내용이 없습니다.',
    'The memory card could not be backed up. The game was not started.': '메모리 카드를 백업할 수 없습니다. 게임을 시작하지 않았습니다.',
    'This memory card needs a FAT32 drive so the game can save to it.': '게임을 저장하려면 이 메모리 카드에 FAT32 드라이브가 필요합니다.',
})
FR.update({
    "Nintendont's card": 'Carte de Nintendont',
    "Dolphin's card": 'Carte de Dolphin',
    "The selected memory card is missing. Choose another card on the game's page.": 'La carte choisie est absente. Choisissez-en une autre sur la page du jeu.',
    'The memory card file could not be read. Nothing was changed.': "Impossible de lire la carte. Rien n'a été modifié.",
    'The memory card could not be backed up. The game was not started.': "Impossible de copier la carte. Le jeu n'a pas démarré.",
    'This memory card needs a FAT32 drive so the game can save to it.': 'Cette carte nécessite un support FAT32 pour sauvegarder le jeu.',
})

T.update({"Cheat file": ("Archivo de trucos", "チートファイル", "Arquivo de códigos", "File dei trucchi")})
KO.update({"Cheat file": "치트 파일"})
FR.update({"Cheat file": "Fichier de codes"})
T.update({
    "Report how it runs": (
        "Informa cómo funciona",
        "動作状況を報告する",
        "Informar como funciona",
        "Segnala come funziona"),
    "This game has no ID, so it can't be reported.": (
        "Este juego no tiene ID, así que no se puede informar.",
        "このゲームにはIDがないため、報告できません。",
        "Este jogo não tem ID, por isso não pode ser relatado.",
        "Questo gioco non ha un ID, quindi non può essere segnalato."),
})
KO.update({
    "Report how it runs": "실행 상태를 보고하기",
    "This game has no ID, so it can't be reported.": "이 게임에는 ID가 없어서 보고할 수 없습니다.",
})
FR.update({
    "Report how it runs": "Signaler son fonctionnement",
    "This game has no ID, so it can't be reported.": "Ce jeu n'a pas d'ID, il ne peut donc pas être signalé.",
})

T.update({
    "Scan the code with a phone to report how this game runs. The form opens with the game filled in. Or go to:": (
        "Escanea el código con el teléfono para informar cómo funciona este juego. El formulario ya incluye el juego. O ve a:",
        "スマートフォンでコードを読み取ると、このゲームの動作状況を報告できます。フォームはゲームが入力された状態で開きます。またはこちらへ:",
        "Escaneie o código com o celular para informar como funciona este jogo. O formulário abre com o jogo já preenchido. Ou acesse:",
        "Scansiona il codice con il telefono per segnalare come funziona questo gioco. Il modulo si apre con il gioco già inserito. Oppure vai a:"),
    "Go to this link to report how this game runs. The form opens with the game filled in:": (
        "Ve a este enlace para informar cómo funciona este juego. El formulario ya incluye el juego:",
        "このリンクから、このゲームの動作状況を報告できます。フォームはゲームが入力された状態で開きます:",
        "Acesse este link para informar como funciona este jogo. O formulário abre com o jogo já preenchido:",
        "Vai a questo link per segnalare come funziona questo gioco. Il modulo si apre con il gioco già inserito:"),
})
KO.update({
    "Scan the code with a phone to report how this game runs. The form opens with the game filled in. Or go to:": "휴대폰으로 코드를 스캔하면 이 게임의 실행 상태를 보고할 수 있습니다. 양식에는 게임이 미리 입력되어 있습니다. 또는 다음 주소로 이동하세요:",
    "Go to this link to report how this game runs. The form opens with the game filled in:": "이 링크에서 이 게임의 실행 상태를 보고할 수 있습니다. 양식에는 게임이 미리 입력되어 있습니다:",
})
FR.update({
    "Scan the code with a phone to report how this game runs. The form opens with the game filled in. Or go to:": "Scannez le code avec un téléphone pour signaler comment ce jeu fonctionne. Le formulaire s'ouvre avec le jeu déjà rempli. Ou allez à :",
    "Go to this link to report how this game runs. The form opens with the game filled in:": "Allez à ce lien pour signaler comment ce jeu fonctionne. Le formulaire s'ouvre avec le jeu déjà rempli :",
})

T.update({
    "Report": ("Informar", "報告", "Informar", "Segnala"),
})
KO.update({
    "Report": "보고",
})
FR.update({
    "Report": "Signaler",
})

T.update({
    "Restart now to apply these settings: {1}. Later keeps your changes for the next start.": (
        "Reinicia ahora para aplicar estos ajustes: {1}. Si eliges Más tarde, se aplicarán la próxima vez que abras RiftWii.",
        "次の設定を今すぐ使うには再起動してください：{1}。「あとで」を選ぶと、次回の起動時に適用されます。",
        "Reinicie agora para aplicar estas configurações: {1}. Se escolher Depois, elas serão aplicadas na próxima vez que abrir o RiftWii.",
        "Riavvia ora per applicare queste impostazioni: {1}. Se scegli Più tardi, saranno applicate al prossimo avvio."),
    "Settings changed: {1}": ("Ajustes cambiados: {1}", "変更した設定：{1}", "Configurações alteradas: {1}", "Impostazioni modificate: {1}"),
})
KO.update({
    "Restart now to apply these settings: {1}. Later keeps your changes for the next start.":
        "이 설정을 적용하려면 지금 다시 시작하세요: {1}. 나중에를 선택하면 다음에 시작할 때 적용됩니다.",
    "Settings changed: {1}": "변경한 설정: {1}",
})
FR.update({
    "Restart now to apply these settings: {1}. Later keeps your changes for the next start.":
        "Redémarrez pour appliquer ces réglages : {1}. Si vous choisissez Plus tard, ils seront appliqués au prochain démarrage.",
    "Settings changed: {1}": "Réglages modifiés : {1}",
})

def check(repo):
    """Every msgid must appear as a literal in the menu's sources, or it
    would never be looked up."""
    sources = ["wii/launch/modplan.cpp", "wii/storage/usbcatalog.cpp", "wii/launch/gclaunch.cpp", "wii/launch/netlaunch.cpp", "wii/core/i18n.cpp", "wii/menu/rift_menu.cpp", "wii/menu/gameextras.cpp", "wii/launch/gcplugin.cpp", "wii/menu/gui_gamegrid.cpp", "wii/launch/channel.cpp", "wii/menu/frontend.cpp",
               "wii/launch/codebuilds.cpp", "wii/menu/gui_searchkeys.cpp", "wii/main.cpp", "wii/menu/vsdmake.cpp",
               "wii/menu/gui_shelf.cpp", "wii/menu/credits.cpp", "wii/menu/memorybudget.cpp", "wii/menu/modtiles.cpp",
               "wii/core/plugins.cpp", "wii/hooks/padhook.cpp", "wii/core/memlimits.cpp", "wii/menu/homescan.cpp", "wii/storage/homebrew.cpp", "wii/online/online.cpp",
               "wii/menu/picturepicker.cpp", "wii/launch/ctgpr.cpp", "wii/launch/launchrun.cpp",
               "src/net/netshare.cpp", "wii/online/netshares.cpp",
               "plugins/appstore/storeui.cpp", "plugins/appstore/storedata.cpp", "plugins/appstore/storeentry.cpp", "src/net/appcatalog.cpp"]
    text = "".join(open(os.path.join(repo, p), encoding="utf-8").read() for p in sources)
    # The credits' paragraphs (wii/menu/credits.txt) go through tr() too,
    # one per line, so a translation of one is looked up there. Lines end
    # as wii/menu/credits.cpp ends them: at LF, CRLF or a lone CR.
    credits = open(os.path.join(repo, "wii/menu/credits.txt"), encoding="utf-8", newline="").read()
    text += "".join('"%s"' % escape(line) for line in re.split(r"\r\n|\r|\n", credits) if line)
    missing = [k for k in T if '"%s"' % escape(k) not in text]
    for k in missing:
        print("not in the sources:", k)
    # And which tr("...") in the menu's code has no entry yet, so new text
    # is not left in English unnoticed.
    import glob
    untranslated = set()
    # The plugins too (docs/PLUGINS.md): their text is shown through the
    # loader's tr(), so it needs its translations here like the menu's.
    code_files = glob.glob(os.path.join(repo, "wii", "**", "*.cpp"), recursive=True)
    for pattern in ("*.c", "*.cpp"):
        code_files += glob.glob(os.path.join(repo, "plugins", "**", pattern), recursive=True)
    for path in sorted(code_files):
        code = open(path, encoding="utf-8").read()
        for m in re.finditer(r'\btr\(\s*"((?:[^"\\]|\\.)*)"', code):
            literal = m.group(1)
            if not any(escape(k) == literal for k in T):
                untranslated.add(literal)
    # A warning, not a failure: new text may land before its translation.
    for k in sorted(untranslated):
        print("warning: no translation yet:", k)
    return not missing


# Wii saves for every game and the emulated NAND on the SD card or USB drive (#487).
T['Wii saves'] = ('Partidas de Wii', 'Wiiのセーブ', 'Saves do Wii', 'Salvataggi Wii')
MORE["ko"]['Wii saves'] = 'Wii 세이브'
MORE["fr"]['Wii saves'] = 'Sauvegardes Wii'
T['NAND keeps'] = ('La NAND guarda', 'NANDに保存', 'A NAND guarda', 'La NAND tiene')
MORE["ko"]['NAND keeps'] = 'NAND 저장 내용'
MORE["fr"]['NAND keeps'] = 'La NAND garde'
T["USB Loader GX's"] = ('La de USB Loader GX', 'USB Loader GXの設定', 'A do USB Loader GX', 'Quella di USB Loader GX')
MORE["ko"]["USB Loader GX's"] = 'USB Loader GX 설정'
MORE["fr"]["USB Loader GX's"] = "Celui d'USB Loader GX"
T['Saves, settings and Miis'] = ('Partidas, ajustes y Miis', 'セーブ、設定、Mii', 'Saves, configurações e Miis', 'Salvataggi, impostazioni e Mii')
MORE["ko"]['Saves, settings and Miis'] = '세이브, 설정, Mii'
MORE["fr"]['Saves, settings and Miis'] = 'Sauvegardes, réglages et Mii'
T['Settings > Games > Wii saves decides.'] = ('Lo decide Ajustes > Juegos > Partidas de Wii.', '設定 > ゲーム > Wiiのセーブで決まります。', 'Configurações > Jogos > Saves do Wii decide.', 'Lo decide Impostazioni > Giochi > Salvataggi Wii.')
MORE["ko"]['Settings > Games > Wii saves decides.'] = '설정 > 게임 > Wii 세이브에서 정합니다.'
MORE["fr"]['Settings > Games > Wii saves decides.'] = 'Paramètres > Jeux > Sauvegardes Wii décide.'

# Settings > Launch screen: the game's box or the log while a game starts.
T["Launch screen"] = ("Pantalla de inicio del juego", "起動画面", "Tela de início do jogo", "Schermata di avvio")
MORE["ko"]["Launch screen"] = "실행 화면"
MORE["fr"]["Launch screen"] = "Écran de lancement"
T["Game's box"] = ("Caja del juego", "ゲームのパッケージ", "Caixa do jogo", "Confezione del gioco")
MORE["ko"]["Game's box"] = "게임 패키지"
MORE["fr"]["Game's box"] = "Boîte du jeu"
T["Log"] = ("Registro", "ログ", "Registro", "Registro")
MORE["ko"]["Log"] = "로그"
MORE["fr"]["Log"] = "Journal"
T["Press any button to see what RiftWii is doing."] = ("Pulsa cualquier botón para ver qué está haciendo RiftWii.", "ボタンを押すとRiftWiiの処理内容を表示します。", "Aperte qualquer botão para ver o que o RiftWii está fazendo.", "Premi un tasto qualsiasi per vedere cosa sta facendo RiftWii.")
MORE["ko"]["Press any button to see what RiftWii is doing."] = "아무 버튼이나 누르면 RiftWii가 하는 일을 볼 수 있습니다."
MORE["fr"]["Press any button to see what RiftWii is doing."] = "Appuyez sur un bouton pour voir ce que fait RiftWii."
T["Press a button on a GameCube controller to see what RiftWii is doing."] = ("Pulsa un botón de un mando de GameCube para ver qué está haciendo RiftWii.", "ゲームキューブコントローラーのボタンを押すとRiftWiiの処理内容を表示します。", "Aperte um botão de um controle de GameCube para ver o que o RiftWii está fazendo.", "Premi un tasto di un controller GameCube per vedere cosa sta facendo RiftWii.")
MORE["ko"]["Press a button on a GameCube controller to see what RiftWii is doing."] = "게임큐브 컨트롤러의 버튼을 누르면 RiftWii가 하는 일을 볼 수 있습니다."
MORE["fr"]["Press a button on a GameCube controller to see what RiftWii is doing."] = "Appuyez sur un bouton d’une manette GameCube pour voir ce que fait RiftWii."


# Game management: own display names and visibility, never file renames.
T['Manage game'] = ('Gestionar juego', 'ゲームの管理', 'Gerenciar jogo', 'Gestisci gioco')
MORE["ko"]['Manage game'] = '게임 관리'
MORE["fr"]['Manage game'] = 'Gérer le jeu'
T['Hide from Home'] = ('Ocultar de Inicio', 'ホームで非表示', 'Ocultar do Início', 'Nascondi da Home')
MORE["ko"]['Hide from Home'] = '홈에서 숨기기'
MORE["fr"]['Hide from Home'] = 'Masquer de l’accueil'
T['Unhide from Home'] = ('Mostrar en Inicio', 'ホームで表示', 'Mostrar no Início', 'Mostra in Home')
MORE["ko"]['Unhide from Home'] = '홈에 표시'
MORE["fr"]['Unhide from Home'] = 'Afficher dans l’accueil'
T['Rename'] = ('Cambiar nombre', '名前の変更', 'Renomear', 'Rinomina')
MORE["ko"]['Rename'] = '이름 바꾸기'
MORE["fr"]['Rename'] = 'Renommer'
T['Restore name'] = ('Restaurar nombre', '元の名前に戻す', 'Restaurar nome', 'Ripristina nome')
MORE["ko"]['Restore name'] = '원래 이름 복원'
MORE["fr"]['Restore name'] = 'Rétablir le nom'
T['Delete this game'] = ('Borrar este juego', 'このゲームを削除', 'Excluir este jogo', 'Elimina questo gioco')
MORE["ko"]['Delete this game'] = '이 게임 삭제'
MORE["fr"]['Delete this game'] = 'Supprimer ce jeu'
T['Show hidden games'] = ('Mostrar juegos ocultos', '非表示のゲームを表示', 'Mostrar jogos ocultos', 'Mostra giochi nascosti')
MORE["ko"]['Show hidden games'] = '숨긴 게임 표시'
MORE["fr"]['Show hidden games'] = 'Afficher les jeux masqués'
T['The game could not be deleted. See session.log for the reason.'] = ('No se pudo borrar el juego. Consulta el motivo en session.log.', 'ゲームを削除できませんでした。理由はsession.logを確認してください。', 'Não foi possível excluir o jogo. Veja o motivo em session.log.', 'Impossibile eliminare il gioco. Vedi il motivo in session.log.')
MORE["ko"]['The game could not be deleted. See session.log for the reason.'] = '게임을 삭제하지 못했습니다. 이유는 session.log를 확인하세요.'
MORE["fr"]['The game could not be deleted. See session.log for the reason.'] = 'Le jeu n’a pas pu être supprimé. Consultez session.log pour la raison.'

T['Hide or rename this game, manage its files, or read about it.'] = ('Oculta o cambia el nombre del juego, gestiona sus archivos o consulta sus datos.', 'ゲームを非表示にしたり、名前を変えたり、ファイルの管理や情報の表示ができます。', 'Oculte ou renomeie o jogo, gerencie seus arquivos ou leia sobre ele.', 'Nascondi o rinomina il gioco, gestisci i suoi file o leggi le informazioni.')
MORE["ko"]['Hide or rename this game, manage its files, or read about it.'] = '게임을 숨기거나 이름을 바꾸고, 파일을 관리하거나 정보를 확인합니다.'
MORE["fr"]['Hide or rename this game, manage its files, or read about it.'] = 'Masquez ou renommez ce jeu, gérez ses fichiers ou consultez ses informations.'



# Game deletion safeguards and name help.
T["Use the game's original name again."] = ('Vuelve a usar el nombre original del juego.', 'ゲームの元の名前を使います。', 'Usa o nome original do jogo novamente.', 'Usa di nuovo il nome originale del gioco.')
MORE["ko"]["Use the game's original name again."] = '게임의 원래 이름을 다시 사용합니다.'
MORE["fr"]["Use the game's original name again."] = 'Rétablit le nom d’origine du jeu.'
T['Kept'] = ('Se conservan', '残します', 'Mantidos', 'Conservati')
MORE["ko"]['Kept'] = '유지됨'
MORE["fr"]['Kept'] = 'Conservées'
T['Could not delete {1}. Some files may already be gone. See session.log for details.'] = ('No se pudo borrar {1}. Puede que algunos archivos ya se hayan borrado. Consulta session.log.', '{1}を削除できませんでした。一部のファイルは削除済みの可能性があります。詳しくはsession.logを確認してください。', 'Não foi possível excluir {1}. Alguns arquivos podem já ter sido removidos. Veja session.log.', 'Impossibile eliminare {1}. Alcuni file potrebbero essere già stati rimossi. Vedi session.log.')
MORE["ko"]['Could not delete {1}. Some files may already be gone. See session.log for details.'] = '{1}을(를) 삭제하지 못했습니다. 일부 파일은 이미 삭제되었을 수 있습니다. 자세한 내용은 session.log를 확인하세요.'
MORE["fr"]['Could not delete {1}. Some files may already be gone. See session.log for details.'] = 'Impossible de supprimer {1}. Certains fichiers ont peut-être déjà été supprimés. Consultez session.log.'

# Optional last-game countdown.
T.update({
    'Starting in {1} seconds. Press any button to cancel.': ('Se iniciará en {1} segundos. Pulsa cualquier botón para cancelar.', '{1}秒後に起動します。中止するにはボタンを押してください。', 'Iniciando em {1} segundos. Pressione qualquer botão para cancelar.', 'Avvio tra {1} secondi. Premi un pulsante per annullare.'),
})
KO.update({
    'Starting in {1} seconds. Press any button to cancel.': '{1}초 후에 시작합니다. 취소하려면 아무 버튼이나 누르세요.',
})
FR.update({
    'Starting in {1} seconds. Press any button to cancel.': 'Démarrage dans {1} secondes. Appuyez sur un bouton pour annuler.',
})

# Memory card choices offered by the other loaders.
T.update({
    "Use this game's card, a shared card, Nintendont's card, Dolphin's card, or a real card in slot A (Wii only).": ('Usa la tarjeta del juego, una compartida, la de Nintendont o Dolphin, o una real en la ranura A (solo Wii).', 'ゲーム専用、共通、Nintendont、Dolphinのカード、またはスロットAの実物のカード（Wiiのみ）を使います。', 'Use o cartão do jogo, um compartilhado, o do Nintendont ou Dolphin, ou um real na entrada A (só no Wii).', 'Usa la scheda del gioco, una condivisa, quella di Nintendont o Dolphin, o una reale nello slot A (solo Wii).'),
    "Use this game's card, a shared card, Nintendont's card, or a real card in slot A (Wii only).": ('Usa la tarjeta del juego, una compartida, la de Nintendont o una real en la ranura A (solo Wii).', 'ゲーム専用、共通、Nintendontのカード、またはスロットAの実物のカード（Wiiのみ）を使います。', 'Use o cartão do jogo, um compartilhado, o do Nintendont ou um real na entrada A (só no Wii).', 'Usa la scheda del gioco, una condivisa, quella di Nintendont o una reale nello slot A (solo Wii).'),
    "Use this game's card, a shared card, Dolphin's card, or a real card in slot A (Wii only).": ('Usa la tarjeta del juego, una compartida, la de Dolphin o una real en la ranura A (solo Wii).', 'ゲーム専用、共通、Dolphinのカード、またはスロットAの実物のカード（Wiiのみ）を使います。', 'Use o cartão do jogo, um compartilhado, o do Dolphin ou um real na entrada A (só no Wii).', 'Usa la scheda del gioco, una condivisa, quella di Dolphin o una reale nello slot A (solo Wii).'),
})
KO.update({
    "Use this game's card, a shared card, Nintendont's card, Dolphin's card, or a real card in slot A (Wii only).": '게임 전용, 공용, Nintendont, Dolphin 카드 또는 슬롯 A의 실제 카드를 사용합니다(Wii만).',
    "Use this game's card, a shared card, Nintendont's card, or a real card in slot A (Wii only).": '게임 전용, 공용, Nintendont 카드 또는 슬롯 A의 실제 카드를 사용합니다(Wii만).',
    "Use this game's card, a shared card, Dolphin's card, or a real card in slot A (Wii only).": '게임 전용, 공용, Dolphin 카드 또는 슬롯 A의 실제 카드를 사용합니다(Wii만).',
})
FR.update({
    "Use this game's card, a shared card, Nintendont's card, Dolphin's card, or a real card in slot A (Wii only).": 'Utilise la carte du jeu, une carte partagée, celle de Nintendont ou Dolphin, ou une vraie carte dans le port A (Wii uniquement).',
    "Use this game's card, a shared card, Nintendont's card, or a real card in slot A (Wii only).": 'Utilise la carte du jeu, une carte partagée, celle de Nintendont ou une vraie carte dans le port A (Wii uniquement).',
    "Use this game's card, a shared card, Dolphin's card, or a real card in slot A (Wii only).": 'Utilise la carte du jeu, une carte partagée, celle de Dolphin ou une vraie carte dans le port A (Wii uniquement).',
})

T.update({
    "Could not save choices": ("No se pudieron guardar las opciones", "設定を保存できませんでした", "Não foi possível guardar as escolhas", "Impossibile salvare le scelte"),
    "Choices for this game could not be saved. Check the SD card is not full or locked.": ("Las opciones de este juego no se pudieron guardar. Comprueba que la tarjeta SD no esté llena ni bloqueada.", "このゲームの設定を保存できませんでした。SDカードがいっぱいやロックされていないか確認してください。", "As escolhas deste jogo não puderam ser guardadas. Verifica se o cartão SD não está cheio nem bloqueado.", "Le scelte per questo gioco non possono essere salvate. Controlla che la scheda SD non sia piena o bloccata."),
    "Play anyway?": ("¿Jugar de todos modos?", "それでもプレイしますか？", "Jogar mesmo assim?", "Giocare comunque?"),
})
KO.update({
    "Could not save choices": "선택 사항을 저장하지 못했습니다",
    "Choices for this game could not be saved. Check the SD card is not full or locked.": "이 게임의 선택 사항을 저장하지 못했습니다. SD 카드가 가득 찼거나 잠겨 있는지 확인하세요.",
    "Play anyway?": "그래도 플레이할까요?",
})
FR.update({
    "Could not save choices": "Impossible d'enregistrer les choix",
    "Choices for this game could not be saved. Check the SD card is not full or locked.": "Les choix pour ce jeu n'ont pas pu être enregistrés. Vérifiez que la carte SD n'est ni pleine ni verrouillée.",
    "Play anyway?": "Jouer quand même ?",
})


# The app store (plugins/appstore, docs/APPSTORE.md) and its Settings row.
T['Search apps'] = ('Buscar apps', 'アプリを検索', 'Buscar apps', 'Cerca app')
MORE["ko"]['Search apps'] = '앱 검색'
MORE["fr"]['Search apps'] = 'Rechercher des applis'
T['System tools'] = ('Herramientas', 'システムツール', 'Ferramentas', 'Strumenti di sistema')
MORE["ko"]['System tools'] = '시스템 도구'
MORE["fr"]['System tools'] = 'Outils système'
T['Game tools'] = ('Para juegos', 'ゲーム用ツール', 'Para jogos', 'Strumenti per giochi')
MORE["ko"]['Game tools'] = '게임 도구'
MORE["fr"]['Game tools'] = 'Outils de jeu'
T['Creative'] = ('Creatividad', 'クリエイティブ', 'Criatividade', 'Creatività')
MORE["ko"]['Creative'] = '창작'
MORE["fr"]['Creative'] = 'Création'
T['Demos and toys'] = ('Demos y juguetes', 'デモとおもちゃ', 'Demos e brinquedos', 'Demo e giocattoli')
MORE["ko"]['Demos and toys'] = '데모와 장난감'
MORE["fr"]['Demos and toys'] = 'Démos et jouets'
T['Media'] = ('Multimedia', 'メディア', 'Mídia', 'Multimedia')
MORE["ko"]['Media'] = '미디어'
MORE["fr"]['Media'] = 'Médias'
T['Internet'] = ('Internet', 'インターネット', 'Internet', 'Internet')
MORE["ko"]['Internet'] = '인터넷'
MORE["fr"]['Internet'] = 'Internet'
T['Online services'] = ('Servicios en línea', 'オンラインサービス', 'Serviços online', 'Servizi online')
MORE["ko"]['Online services'] = '온라인 서비스'
MORE["fr"]['Online services'] = 'Services en ligne'
T['Loaders'] = ('Cargadores', 'ローダー', 'Carregadores', 'Loader')
MORE["ko"]['Loaders'] = '로더'
MORE["fr"]['Loaders'] = 'Chargeurs'
T['My apps'] = ('Mis apps', 'マイアプリ', 'Meus apps', 'Le mie app')
MORE["ko"]['My apps'] = '내 앱'
MORE["fr"]['My apps'] = 'Mes applis'
T['Getting the list of apps...'] = ('Obteniendo la lista de apps...', 'アプリのリストを取得中...', 'Obtendo a lista de apps...', "Download dell'elenco delle app...")
MORE["ko"]['Getting the list of apps...'] = '앱 목록을 받는 중...'
MORE["fr"]['Getting the list of apps...'] = 'Récupération de la liste des applis...'
T['Could not get the list of apps: {1}'] = ('No se pudo obtener la lista de apps: {1}', 'アプリのリストを取得できませんでした: {1}', 'Não foi possível obter a lista de apps: {1}', "Impossibile ottenere l'elenco delle app: {1}")
MORE["ko"]['Could not get the list of apps: {1}'] = '앱 목록을 받을 수 없습니다: {1}'
MORE["fr"]['Could not get the list of apps: {1}'] = 'Impossible de récupérer la liste des applis : {1}'
T['No app matches {1}.'] = ('Ninguna app coincide con {1}.', '{1}に合うアプリはありません。', 'Nenhum app corresponde a {1}.', 'Nessuna app corrisponde a {1}.')
MORE["ko"]['No app matches {1}.'] = '{1}에 맞는 앱이 없습니다.'
MORE["fr"]['No app matches {1}.'] = 'Aucune appli ne correspond à {1}.'
T['No apps from here are on the SD card yet.'] = ('Aún no hay en la tarjeta SD apps de aquí.', 'ここから入れたアプリはまだSDカードにありません。', 'Ainda não há apps daqui no cartão SD.', 'Sulla scheda SD non ci sono ancora app da qui.')
MORE["ko"]['No apps from here are on the SD card yet.'] = '아직 여기서 받은 앱이 SD 카드에 없습니다.'
MORE["fr"]['No apps from here are on the SD card yet.'] = "Aucune appli d'ici n'est encore sur la carte SD."
T['On the SD card'] = ('En la tarjeta SD', 'SDカードにあり', 'No cartão SD', 'Sulla scheda SD')
MORE["ko"]['On the SD card'] = 'SD 카드에 있음'
MORE["fr"]['On the SD card'] = 'Sur la carte SD'
T['You have RiftWii {1}.'] = ('Tienes RiftWii {1}.', 'RiftWii {1}を使用中です。', 'Você tem o RiftWii {1}.', 'Hai RiftWii {1}.')
MORE["ko"]['You have RiftWii {1}.'] = 'RiftWii {1} 사용 중입니다.'
MORE["fr"]['You have RiftWii {1}.'] = 'Vous avez RiftWii {1}.'
T['Get it on a PC'] = ('Consíguela en un PC', 'パソコンで入手', 'Obtenha num PC', 'Scaricala da un PC')
MORE["ko"]['Get it on a PC'] = 'PC에서 받기'
MORE["fr"]['Get it on a PC'] = 'À obtenir sur un PC'
T['Its own page'] = ('Su página', '公式ページ', 'Página dele', 'La sua pagina')
MORE["ko"]['Its own page'] = '공식 페이지'
MORE["fr"]['Its own page'] = 'Sa page'
T['{1} does the same and is kept up to date.'] = ('{1} hace lo mismo y se mantiene al día.', '{1}も同じことができ、更新が続いています。', '{1} faz o mesmo e é mantido em dia.', '{1} fa lo stesso ed è aggiornata.')
MORE["ko"]['{1} does the same and is kept up to date.'] = '{1}도 같은 일을 하며 계속 업데이트됩니다.'
MORE["fr"]['{1} does the same and is kept up to date.'] = '{1} fait la même chose et reste à jour.'
T['Newer app'] = ('App más nueva', '新しいアプリ', 'App mais novo', 'App più recente')
MORE["ko"]['Newer app'] = '새 앱'
MORE["fr"]['Newer app'] = 'Appli plus récente'
T['Next page'] = ('Página siguiente', '次のページ', 'Próxima página', 'Pagina successiva')
MORE["ko"]['Next page'] = '다음 페이지'
MORE["fr"]['Next page'] = 'Page suivante'
T['Installed, version {1}'] = ('Instalada, versión {1}', 'インストール済み、バージョン{1}', 'Instalado, versão {1}', 'Installata, versione {1}')
MORE["ko"]['Installed, version {1}'] = '설치됨, 버전 {1}'
MORE["fr"]['Installed, version {1}'] = 'Installée, version {1}'
T['Version {1}, {2}'] = ('Versión {1}, {2}', 'バージョン{1}、{2}', 'Versão {1}, {2}', 'Versione {1}, {2}')
MORE["ko"]['Version {1}, {2}'] = '버전 {1}, {2}'
MORE["fr"]['Version {1}, {2}'] = 'Version {1}, {2}'
T['It is on the SD card already. Put version {1} in its place.'] = ('Ya está en la tarjeta SD. Pon la versión {1} en su lugar.', 'すでにSDカードにあります。バージョン{1}に置き換えます。', 'Já está no cartão SD. Coloque a versão {1} no lugar.', 'È già sulla scheda SD. Metti la versione {1} al suo posto.')
MORE["ko"]['It is on the SD card already. Put version {1} in its place.'] = '이미 SD 카드에 있습니다. 버전 {1}(으)로 바꿉니다.'
MORE["fr"]['It is on the SD card already. Put version {1} in its place.'] = 'Elle est déjà sur la carte SD. Mettre la version {1} à sa place.'
T["The Wii can't unpack it: scan the code."] = ('La Wii no puede descomprimirla: escanea el código.', 'Wiiでは展開できません。コードを読み取ってください。', 'O Wii não consegue descompactá-lo: leia o código.', 'La Wii non può estrarla: scansiona il codice.')
MORE["ko"]["The Wii can't unpack it: scan the code."] = 'Wii에서 풀 수 없습니다. 코드를 스캔하세요.'
MORE["fr"]["The Wii can't unpack it: scan the code."] = "La Wii ne peut pas l'extraire : scannez le code."
T['To the SD card, {1}'] = ('A la tarjeta SD, {1}', 'SDカードへ、{1}', 'Para o cartão SD, {1}', 'Sulla scheda SD, {1}')
MORE["ko"]['To the SD card, {1}'] = 'SD 카드에, {1}'
MORE["fr"]['To the SD card, {1}'] = 'Sur la carte SD, {1}'
T['Finishing...'] = ('Terminando...', '仕上げ中...', 'Terminando...', 'Completamento...')
MORE["ko"]['Finishing...'] = '마무리하는 중...'
MORE["fr"]['Finishing...'] = 'Finalisation...'
T['Remove {1}?'] = ('¿Quitar {1}?', '{1}を削除しますか?', 'Remover {1}?', 'Rimuovere {1}?')
MORE["ko"]['Remove {1}?'] = '{1}을(를) 삭제할까요?'
MORE["fr"]['Remove {1}?'] = 'Supprimer {1} ?'
T['This app is in sd:/apps already, not put there from here. Version {1} replaces its files; its own settings stay.'] = ('Esta app ya está en sd:/apps, pero no se instaló desde aquí. La versión {1} reemplaza sus archivos; sus ajustes se quedan.', 'このアプリはすでにsd:/appsにありますが、ここから入れたものではありません。バージョン{1}でファイルを置き換えます。設定は残ります。', 'Este app já está em sd:/apps, mas não foi colocado daqui. A versão {1} substitui os arquivos; as configurações dele ficam.', 'Questa app è già in sd:/apps, ma non è stata messa da qui. La versione {1} ne sostituisce i file; le sue impostazioni restano.')
MORE["ko"]['This app is in sd:/apps already, not put there from here. Version {1} replaces its files; its own settings stay.'] = '이 앱은 이미 sd:/apps에 있지만 여기서 설치한 것이 아닙니다. 버전 {1}이(가) 파일을 바꾸며 설정은 남습니다.'
MORE["fr"]['This app is in sd:/apps already, not put there from here. Version {1} replaces its files; its own settings stay.'] = "Cette appli est déjà dans sd:/apps, sans avoir été installée d'ici. La version {1} remplace ses fichiers ; ses réglages restent."
T["Installed. Find it in Home's Homebrew view."] = ('Instalada. Búscala en la vista Homebrew de Inicio.', 'インストールしました。ホームのHomebrew表示にあります。', 'Instalado. Ele está na visão Homebrew da tela inicial.', 'Installata. La trovi nella vista Homebrew della Home.')
MORE["ko"]["Installed. Find it in Home's Homebrew view."] = '설치했습니다. 홈의 홈브루 보기에 있습니다.'
MORE["fr"]["Installed. Find it in Home's Homebrew view."] = "Installée. Elle est dans la vue Homebrew de l'accueil."
T['Its program goes. Its saves and settings stay until you say otherwise.'] = ('Se borra el programa. Sus partidas y ajustes se quedan, salvo que digas lo contrario.', 'プログラムを削除します。セーブと設定は、消すと決めるまで残ります。', 'O programa é apagado. Os saves e as configurações ficam, a não ser que você diga o contrário.', 'Il programma viene eliminato. Salvataggi e impostazioni restano, a meno che tu non dica altrimenti.')
MORE["ko"]['Its program goes. Its saves and settings stay until you say otherwise.'] = '프로그램을 지웁니다. 세이브와 설정은 지우라고 할 때까지 남습니다.'
MORE["fr"]['Its program goes. Its saves and settings stay until you say otherwise.'] = 'Le programme est supprimé. Ses sauvegardes et réglages restent, sauf si vous en décidez autrement.'
T['Remove its saves too?'] = ('¿Quitar también sus partidas?', 'セーブも削除しますか？', 'Remover os saves também?', 'Rimuovere anche i salvataggi?')
MORE["ko"]['Remove its saves too?'] = '세이브도 지울까요?'
MORE["fr"]['Remove its saves too?'] = 'Supprimer aussi ses sauvegardes ?'
T["Remove them deletes everything in {1}: its saves and settings, and an emulator's games, covers and cheats if it keeps them there."] = ('Quitarlos elimina todo lo que hay en {1}: sus partidas y ajustes, y los juegos, carátulas y trucos de un emulador si los guarda ahí.', '「削除する」を選ぶと{1}の中身がすべて消えます。セーブと設定、そしてエミュレーターがそこに置いたゲーム、カバー、チートもです。', 'Remover apaga tudo o que há em {1}: os saves e as configurações, e os jogos, capas e cheats de um emulador se ele os guarda ali.', "Rimuovili cancella tutto ciò che c'è in {1}: salvataggi e impostazioni, e giochi, copertine e trucchi di un emulatore se li tiene lì.")
MORE["ko"]["Remove them deletes everything in {1}: its saves and settings, and an emulator's games, covers and cheats if it keeps them there."] = '지우기를 고르면 {1} 안의 모든 것이 지워집니다. 세이브와 설정, 그리고 에뮬레이터가 거기 둔 게임, 커버, 치트도 지워집니다.'
MORE["fr"]["Remove them deletes everything in {1}: its saves and settings, and an emulator's games, covers and cheats if it keeps them there."] = "Les supprimer efface tout ce qui est dans {1} : sauvegardes et réglages, et les jeux, jaquettes et codes d'un émulateur s'il les y garde."
T['The list has no apps.'] = ('La lista no tiene apps.', 'リストにアプリがありません。', 'A lista não tem apps.', "L'elenco non ha app.")
MORE["ko"]['The list has no apps.'] = '목록에 앱이 없습니다.'
MORE["fr"]['The list has no apps.'] = "La liste n'a aucune appli."
T['Remove them'] = ('Quitarlos', '削除する', 'Remover', 'Rimuovili')
MORE["ko"]['Remove them'] = '지우기'
MORE["fr"]['Remove them'] = 'Les supprimer'
T['Keep them'] = ('Guardarlos', '残す', 'Manter', 'Tienili')
MORE["ko"]['Keep them'] = '남기기'
MORE["fr"]['Keep them'] = 'Les garder'
T['Removed. Its saves are kept.'] = ('Quitada. Sus partidas se guardan.', '削除しました。セーブは残しています。', 'Removido. Os saves ficaram.', 'Rimossa. I salvataggi restano.')
MORE["ko"]['Removed. Its saves are kept.'] = '삭제했습니다. 세이브는 남겼습니다.'
MORE["fr"]['Removed. Its saves are kept.'] = 'Supprimée. Ses sauvegardes restent.'
T['Without a Wii Remote'] = ('Sin Wiimote', 'Wiiリモコンなしで', 'Sem Wii Remote', 'Senza Wii Remote')
MORE["ko"]['Without a Wii Remote'] = 'Wii 리모컨 없이'
MORE["fr"]['Without a Wii Remote'] = 'Sans Télécommande Wii'
T['Wii only'] = ('Solo Wii', 'Wii専用', 'Só Wii', 'Solo Wii')
MORE["ko"]['Wii only'] = 'Wii 전용'
MORE["fr"]['Wii only'] = 'Wii seulement'
T['Install {1}?'] = ('¿Instalar {1}?', '{1}をインストールしますか？', 'Instalar {1}?', 'Installare {1}?')
MORE["ko"]['Install {1}?'] = '{1}을(를) 설치할까요?'
MORE["fr"]['Install {1}?'] = 'Installer {1} ?'
T['It is listed for the Wii only and may not work on a Wii U.'] = ('Está indicada solo para Wii y puede que no funcione en una Wii U.', 'Wii専用と書かれていて、Wii Uでは動かないことがあります。', 'Está indicado só para Wii e pode não funcionar num Wii U.', 'È indicata solo per Wii e potrebbe non funzionare su Wii U.')
MORE["ko"]['It is listed for the Wii only and may not work on a Wii U.'] = 'Wii 전용으로 나와 있어 Wii U에서는 안 될 수 있습니다.'
MORE["fr"]['It is listed for the Wii only and may not work on a Wii U.'] = 'Elle est indiquée pour la Wii seulement et peut ne pas marcher sur Wii U.'
T['Install anyway'] = ('Instalar igualmente', 'それでも入れる', 'Instalar mesmo assim', 'Installa comunque')
MORE["ko"]['Install anyway'] = '그래도 설치'
MORE["fr"]['Install anyway'] = 'Installer quand même'
T['Works with'] = ('Funciona con', '対応コントローラー', 'Funciona com', 'Funziona con')
MORE["ko"]['Works with'] = '지원 컨트롤러'
MORE["fr"]['Works with'] = 'Marche avec'
T['Listed for the Wii only, {1}'] = ('Solo para Wii, {1}', 'Wii専用、{1}', 'Só para Wii, {1}', 'Solo per Wii, {1}')
MORE["ko"]['Listed for the Wii only, {1}'] = 'Wii 전용, {1}'
MORE["fr"]['Listed for the Wii only, {1}'] = 'Pour la Wii seulement, {1}'
T['{1} is removed.'] = ('{1} se ha quitado.', '{1}を削除しました。', '{1} foi removido.', '{1} è stata rimossa.')
MORE["ko"]['{1} is removed.'] = '{1}을(를) 삭제했습니다.'
MORE["fr"]['{1} is removed.'] = '{1} est supprimée.'
T['{1} was not installed'] = ('{1} no se instaló', '{1}はインストールされませんでした', '{1} não foi instalado', '{1} non è stata installata')
MORE["ko"]['{1} was not installed'] = '{1}이(가) 설치되지 않았습니다'
MORE["fr"]['{1} was not installed'] = "{1} n'a pas été installée"
T['{1} was not removed'] = ('{1} no se quitó', '{1}は削除されませんでした', '{1} não foi removido', '{1} non è stata rimossa')
MORE["ko"]['{1} was not removed'] = '{1}이(가) 삭제되지 않았습니다'
MORE["fr"]['{1} was not removed'] = "{1} n'a pas été supprimée"
T['Search: {1}'] = ('Buscar: {1}', '検索: {1}', 'Busca: {1}', 'Ricerca: {1}')
MORE["ko"]['Search: {1}'] = '검색: {1}'
MORE["fr"]['Search: {1}'] = 'Recherche : {1}'

T['My apps ({1})'] = ('Mis apps ({1})', 'マイアプリ({1})', 'Meus apps ({1})', 'Le mie app ({1})')
MORE["ko"]['My apps ({1})'] = '내 앱 ({1})'
MORE["fr"]['My apps ({1})'] = 'Mes applis ({1})'

T['Downloading...'] = ('Descargando...', 'ダウンロード中...', 'Baixando...', 'Download in corso...')
MORE["ko"]['Downloading...'] = '다운로드 중...'
MORE["fr"]['Downloading...'] = 'Téléchargement...'
T['Checking the file...'] = ('Comprobando el archivo...', 'ファイルを確認中...', 'Conferindo o arquivo...', 'Verifica del file...')
MORE["ko"]['Checking the file...'] = '파일을 확인하는 중...'
MORE["fr"]['Checking the file...'] = 'Vérification du fichier...'
T['Unpacking...'] = ('Descomprimiendo...', '展開中...', 'Descompactando...', 'Estrazione...')
MORE["ko"]['Unpacking...'] = '압축 해제 중...'
MORE["fr"]['Unpacking...'] = 'Décompression...'
T['{1} of {2}'] = ('{1} de {2}', '{1} / {2}', '{1} de {2}', '{1} di {2}')
MORE["ko"]['{1} of {2}'] = '{1} / {2}'
MORE["fr"]['{1} of {2}'] = '{1} sur {2}'
T['{1} of {2} files'] = ('{1} de {2} archivos', '{1} / {2}ファイル', '{1} de {2} arquivos', '{1} di {2} file')
MORE["ko"]['{1} of {2} files'] = '파일 {1} / {2}'
MORE["fr"]['{1} of {2} files'] = '{1} fichiers sur {2}'

T['Another app is being installed. Try again when it is done.'] = ('Se está instalando otra app. Inténtalo de nuevo cuando termine.', 'ほかのアプリをインストール中です。終わってからもう一度試してください。', 'Outro app está sendo instalado. Tente de novo quando terminar.', "È in corso l'installazione di un'altra app. Riprova quando ha finito.")
MORE["ko"]['Another app is being installed. Try again when it is done.'] = '다른 앱을 설치하는 중입니다. 끝난 뒤 다시 시도하세요.'
MORE["fr"]['Another app is being installed. Try again when it is done.'] = "Une autre appli est en cours d'installation. Réessayez quand elle sera terminée."

T['Get more mods...'] = ('Obtener más mods...', 'MODをさらに入手...', 'Obter mais mods...', 'Scarica altre mod...')
MORE["ko"]['Get more mods...'] = '모드 더 받기...'
MORE["fr"]['Get more mods...'] = 'Obtenir d\'autres mods...'
T['Riivolution mods for this game from GameBanana: pick one and it is put on the SD card.'] = ('Mods de Riivolution para este juego desde GameBanana: elige uno y se copia en la tarjeta SD.', 'GameBananaにあるこのゲームのRiivolution MOD。選ぶとSDカードに入ります。', 'Mods de Riivolution para este jogo do GameBanana: escolha um e ele vai para o cartão SD.', 'Mod Riivolution per questo gioco da GameBanana: scegline una e viene copiata sulla scheda SD.')
MORE["ko"]['Riivolution mods for this game from GameBanana: pick one and it is put on the SD card.'] = 'GameBanana의 이 게임용 Riivolution 모드입니다. 고르면 SD 카드에 들어갑니다.'
MORE["fr"]['Riivolution mods for this game from GameBanana: pick one and it is put on the SD card.'] = 'Des mods Riivolution pour ce jeu depuis GameBanana : choisissez-en un et il est mis sur la carte SD.'
T['Mods for {1}'] = ('Mods para {1}', '{1}のMOD', 'Mods para {1}', 'Mod per {1}')
MORE["ko"]['Mods for {1}'] = '{1} 모드'
MORE["fr"]['Mods for {1}'] = 'Mods pour {1}'
T['Getting the list of mods...'] = ('Obteniendo la lista de mods...', 'MODの一覧を取得中...', 'Obtendo a lista de mods...', 'Scaricamento dell\'elenco delle mod...')
MORE["ko"]['Getting the list of mods...'] = '모드 목록을 받는 중...'
MORE["fr"]['Getting the list of mods...'] = 'Récupération de la liste des mods...'
T['Could not get the list of mods: {1}'] = ('No se pudo obtener la lista de mods: {1}', 'MODの一覧を取得できませんでした: {1}', 'Não foi possível obter a lista de mods: {1}', 'Impossibile scaricare l\'elenco delle mod: {1}')
MORE["ko"]['Could not get the list of mods: {1}'] = '모드 목록을 받지 못했습니다: {1}'
MORE["fr"]['Could not get the list of mods: {1}'] = 'Impossible de récupérer la liste des mods : {1}'
T['GameBanana has no Riivolution mods for this game yet.'] = ('GameBanana aún no tiene mods de Riivolution para este juego.', 'GameBananaにはこのゲームのRiivolution MODがまだありません。', 'O GameBanana ainda não tem mods de Riivolution para este jogo.', 'GameBanana non ha ancora mod Riivolution per questo gioco.')
MORE["ko"]['GameBanana has no Riivolution mods for this game yet.'] = 'GameBanana에 아직 이 게임의 Riivolution 모드가 없습니다.'
MORE["fr"]['GameBanana has no Riivolution mods for this game yet.'] = 'GameBanana n\'a pas encore de mod Riivolution pour ce jeu.'
T['This mod is on the SD card already, not put there from here. Version {1} replaces its XML and the files in its folders.'] = ('Este mod ya está en la tarjeta SD, no se puso desde aquí. La versión {1} sustituye su XML y los archivos de sus carpetas.', 'このMODはここから入れたものではなく、すでにSDカードにあります。バージョン{1}がXMLとフォルダ内のファイルを置き換えます。', 'Este mod já está no cartão SD, não foi colocado daqui. A versão {1} substitui o XML e os arquivos das pastas dele.', 'Questa mod è già sulla scheda SD, non messa da qui. La versione {1} sostituisce il suo XML e i file nelle sue cartelle.')
MORE["ko"]['This mod is on the SD card already, not put there from here. Version {1} replaces its XML and the files in its folders.'] = '이 모드는 여기서 넣은 것이 아니라 이미 SD 카드에 있습니다. 버전 {1}이(가) XML과 폴더의 파일을 바꿉니다.'
MORE["fr"]['This mod is on the SD card already, not put there from here. Version {1} replaces its XML and the files in its folders.'] = "Ce mod est déjà sur la carte SD, sans être venu d'ici. La version {1} remplace son XML et les fichiers de ses dossiers."
T['Installed. It is on this game\'s Mods page.'] = ('Instalado. Está en la página Mods de este juego.', '入りました。このゲームのMODページにあります。', 'Instalado. Está na página Mods deste jogo.', 'Installata. È nella pagina Mod di questo gioco.')
MORE["ko"]['Installed. It is on this game\'s Mods page.'] = '설치했습니다. 이 게임의 모드 페이지에 있습니다.'
MORE["fr"]['Installed. It is on this game\'s Mods page.'] = 'Installé. Il est dans la page Mods de ce jeu.'
T['Game'] = ('Juego', 'ゲーム', 'Jogo', 'Gioco')
MORE["ko"]['Game'] = '게임'
MORE["fr"]['Game'] = 'Jeu'
T['Riivolution mods for your games, from GameBanana.'] = ('Mods de Riivolution para tus juegos, desde GameBanana.', 'GameBananaのRiivolution MOD。', 'Mods de Riivolution para seus jogos, do GameBanana.', 'Mod Riivolution per i tuoi giochi, da GameBanana.')
MORE["ko"]['Riivolution mods for your games, from GameBanana.'] = 'GameBanana의 Riivolution 모드.'
MORE["fr"]['Riivolution mods for your games, from GameBanana.'] = 'Des mods Riivolution pour vos jeux, depuis GameBanana.'
T['Games made by the homebrew community.'] = ('Juegos creados por la comunidad homebrew.', 'ホームブリューのコミュニティが作ったゲーム。', 'Jogos feitos pela comunidade homebrew.', 'Giochi creati dalla comunità homebrew.')
MORE["ko"]['Games made by the homebrew community.'] = '홈브루 커뮤니티가 만든 게임.'
MORE["fr"]['Games made by the homebrew community.'] = 'Des jeux faits par la communauté homebrew.'
T['Play games made for older consoles and computers.'] = ('Juega a juegos de consolas y ordenadores antiguos.', '昔のゲーム機やパソコンのゲームを遊べます。', 'Jogue jogos de consoles e computadores antigos.', 'Gioca ai giochi di vecchie console e computer.')
MORE["ko"]['Play games made for older consoles and computers.'] = '옛날 게임기와 컴퓨터의 게임을 즐기세요.'
MORE["fr"]['Play games made for older consoles and computers.'] = 'Jouez aux jeux des anciennes consoles et ordinateurs.'
T['Look after the Wii itself: backups, storage and setup.'] = ('Cuida la propia Wii: copias, almacenamiento y ajustes.', 'Wii本体の管理：バックアップ、保存、設定。', 'Cuide do próprio Wii: backups, armazenamento e ajustes.', 'Cura la Wii stessa: backup, memoria e impostazioni.')
MORE["ko"]['Look after the Wii itself: backups, storage and setup.'] = 'Wii 본체 관리: 백업, 저장 공간, 설정.'
MORE["fr"]['Look after the Wii itself: backups, storage and setup.'] = 'Prenez soin de la Wii : sauvegardes, stockage et réglages.'
T['Save editors, mod tools and other help for games.'] = ('Editores de partidas, herramientas de mods y más.', 'セーブエディターやMODツールなど、ゲームの手助けに。', 'Editores de saves, ferramentas de mods e outras ajudas.', 'Editor di salvataggi, strumenti per mod e altri aiuti.')
MORE["ko"]['Save editors, mod tools and other help for games.'] = '세이브 편집기, 모드 도구 등 게임을 돕는 앱.'
MORE["fr"]['Save editors, mod tools and other help for games.'] = 'Éditeurs de sauvegardes, outils de mods et autres aides.'
T['Change how the Wii Menu looks and what it does.'] = ('Cambia el aspecto y las funciones del Menú de Wii.', 'Wiiメニューの見た目や働きを変えます。', 'Mude a aparência e as funções do Menu Wii.', "Cambia l'aspetto e le funzioni del Menu Wii.")
MORE["ko"]['Change how the Wii Menu looks and what it does.'] = 'Wii 메뉴의 모양과 기능을 바꿉니다.'
MORE["fr"]['Change how the Wii Menu looks and what it does.'] = "Changez l'apparence et les fonctions du Menu Wii."
T['Test, set up and use more kinds of controllers.'] = ('Prueba, configura y usa más tipos de mandos.', 'いろいろなコントローラーをテストして使えます。', 'Teste, configure e use mais tipos de controles.', 'Prova, configura e usa più tipi di controller.')
MORE["ko"]['Test, set up and use more kinds of controllers.'] = '더 많은 종류의 컨트롤러를 테스트하고 쓰세요.'
MORE["fr"]['Test, set up and use more kinds of controllers.'] = 'Testez, réglez et utilisez plus de types de manettes.'
T['Draw, paint, write and make music.'] = ('Dibuja, pinta, escribe y haz música.', '絵をかいたり、文を書いたり、音楽を作ったり。', 'Desenhe, pinte, escreva e faça música.', 'Disegna, dipingi, scrivi e fai musica.')
MORE["ko"]['Draw, paint, write and make music.'] = '그리고, 칠하고, 쓰고, 음악을 만드세요.'
MORE["fr"]['Draw, paint, write and make music.'] = 'Dessinez, peignez, écrivez et faites de la musique.'
T['Small demos, toys and fun experiments.'] = ('Pequeñas demos, juguetes y experimentos divertidos.', '小さなデモやおもちゃ、楽しい実験。', 'Pequenas demos, brinquedos e experimentos divertidos.', 'Piccole demo, giocattoli ed esperimenti divertenti.')
MORE["ko"]['Small demos, toys and fun experiments.'] = '작은 데모, 장난감, 재미있는 실험.'
MORE["fr"]['Small demos, toys and fun experiments.'] = 'Petites démos, jouets et expériences amusantes.'
T['Watch videos, play music and look at pictures.'] = ('Mira vídeos, escucha música y ve fotos.', '動画を見たり、音楽を聞いたり、写真を見たり。', 'Assista a vídeos, ouça música e veja fotos.', 'Guarda video, ascolta musica e sfoglia foto.')
MORE["ko"]['Watch videos, play music and look at pictures.'] = '동영상을 보고, 음악을 듣고, 사진을 보세요.'
MORE["fr"]['Watch videos, play music and look at pictures.'] = 'Vidéos, musique et photos sur la Wii.'
T['Browse, chat and read on the internet.'] = ('Navega, chatea y lee en internet.', 'インターネットを見たり、チャットしたり。', 'Navegue, converse e leia na internet.', 'Naviga, chatta e leggi su internet.')
MORE["ko"]['Browse, chat and read on the internet.'] = '인터넷에서 검색하고, 채팅하고, 읽으세요.'
MORE["fr"]['Browse, chat and read on the internet.'] = 'Naviguez, discutez et lisez sur internet.'
T["Bring the Wii's online play and channels back."] = ('Recupera el juego en línea y los canales de Wii.', 'Wiiのオンラインプレイとチャンネルを取り戻します。', 'Traga de volta o jogo online e os canais do Wii.', 'Riporta il gioco online e i canali della Wii.')
MORE["ko"]["Bring the Wii's online play and channels back."] = 'Wii의 온라인 플레이와 채널을 되살립니다.'
MORE["fr"]["Bring the Wii's online play and channels back."] = 'Retrouvez le jeu en ligne et les chaînes de la Wii.'
T['Start games and apps from USB drives and SD cards.'] = ('Inicia juegos y apps desde unidades USB y tarjetas SD.', 'USBドライブやSDカードからゲームやアプリを起動。', 'Inicie jogos e apps de pendrives USB e cartões SD.', 'Avvia giochi e app da unità USB e schede SD.')
MORE["ko"]['Start games and apps from USB drives and SD cards.'] = 'USB 드라이브와 SD 카드에서 게임과 앱을 실행합니다.'
MORE["fr"]['Start games and apps from USB drives and SD cards.'] = 'Lancez jeux et applis depuis une clé USB ou une carte SD.'
T['Everything else.'] = ('Todo lo demás.', 'そのほかすべて。', 'Todo o resto.', 'Tutto il resto.')
MORE["ko"]['Everything else.'] = '그 밖의 모든 것.'
MORE["fr"]['Everything else.'] = 'Tout le reste.'
T['{1} installed'] = ('{1} instaladas', '{1}個インストール済み', '{1} instalados', '{1} installate')
MORE["ko"]['{1} installed'] = '{1}개 설치됨'
MORE["fr"]['{1} installed'] = '{1} installées'
T['RiftWii is still reading the drives. Open the Rift Store again in a moment.'] = ('RiftWii aún está leyendo las unidades. Abre la Rift Store de nuevo en un momento.', 'RiftWiiはまだドライブを読んでいます。少ししてからもう一度Rift Storeを開いてください。', 'O RiftWii ainda está lendo as unidades. Abra a Rift Store de novo daqui a pouco.', 'RiftWii sta ancora leggendo le unità. Riapri il Rift Store tra un momento.')
MORE["ko"]['RiftWii is still reading the drives. Open the Rift Store again in a moment.'] = 'RiftWii가 아직 드라이브를 읽고 있습니다. 잠시 후 Rift Store를 다시 여세요.'
MORE["fr"]['RiftWii is still reading the drives. Open the Rift Store again in a moment.'] = 'RiftWii lit encore les disques. Rouvrez le Rift Store dans un instant.'
T['Type the PIN to open the Rift Store.'] = ('Escribe el PIN para abrir la Rift Store.', 'Rift Storeを開くにはPINを入力してください。', 'Digite o PIN para abrir a Rift Store.', 'Digita il PIN per aprire il Rift Store.')
MORE["ko"]['Type the PIN to open the Rift Store.'] = 'Rift Store를 열려면 PIN을 입력하세요.'
MORE["fr"]['Type the PIN to open the Rift Store.'] = 'Tapez le code PIN pour ouvrir le Rift Store.'
T['1 installed'] = ('1 instalada', '1個インストール済み', '1 instalado', '1 installata')
MORE["ko"]['1 installed'] = '1개 설치됨'
MORE["fr"]['1 installed'] = '1 installée'
T['No app in the list is marked as working without a Wii Remote. Press - to show them all.'] = ('Ninguna app de la lista dice funcionar sin Wii Remote. Pulsa - para verlas todas.', 'Wiiリモコンなしで使えると書かれたアプリはリストにありません。-ですべて表示します。', 'Nenhum app da lista diz funcionar sem Wii Remote. Aperte - para ver todos.', "Nessuna app dell'elenco risulta usabile senza Wii Remote. Premi - per vederle tutte.")
MORE["ko"]['No app in the list is marked as working without a Wii Remote. Press - to show them all.'] = 'Wii 리모컨 없이 쓸 수 있다고 표시된 앱이 목록에 없습니다. -를 누르면 모두 보입니다.'
MORE["fr"]['No app in the list is marked as working without a Wii Remote. Press - to show them all.'] = "Aucune appli de la liste n'indique fonctionner sans Wiimote. Appuyez sur - pour toutes les voir."
T['Version {1}, for the Wii only'] = ('Versión {1}, solo para Wii', 'バージョン{1}、Wii専用', 'Versão {1}, só para Wii', 'Versione {1}, solo per Wii')
MORE["ko"]['Version {1}, for the Wii only'] = '버전 {1}, Wii 전용'
MORE["fr"]['Version {1}, for the Wii only'] = 'Version {1}, pour la Wii seulement'

T['Size'] = ('Tamaño', 'サイズ', 'Tamanho', 'Dimensione')
MORE["ko"]['Size'] = '크기'
MORE["fr"]['Size'] = 'Taille'
T['Works on'] = ('Funciona en', '対応機種', 'Funciona em', 'Funziona su')
MORE["ko"]['Works on'] = '지원 기기'
MORE["fr"]['Works on'] = 'Fonctionne sur'
T['License'] = ('Licencia', 'ライセンス', 'Licença', 'Licenza')
MORE["ko"]['License'] = '라이선스'
MORE["fr"]['License'] = 'Licence'

T['{1}.{2} MB'] = ('{1},{2} MB', '{1}.{2} MB', '{1},{2} MB', '{1},{2} MB')
MORE["ko"]['{1}.{2} MB'] = '{1}.{2} MB'
MORE["fr"]['{1}.{2} MB'] = '{1},{2} Mo'
T['{1} KB'] = ('{1} KB', '{1} KB', '{1} KB', '{1} KB')
MORE["ko"]['{1} KB'] = '{1} KB'
MORE["fr"]['{1} KB'] = '{1} Ko'
T['The SD card is too full. Make {1} of room and try again.'] = ('La tarjeta SD está demasiado llena. Libera {1} y vuelve a intentarlo.', 'SDカードの空きが足りません。{1}の空きを作ってからもう一度試してください。', 'O cartão SD está cheio demais. Libere {1} e tente de novo.', 'La scheda SD è troppo piena. Libera {1} e riprova.')
MORE["ko"]['The SD card is too full. Make {1} of room and try again.'] = 'SD 카드 공간이 부족합니다. {1}를 비운 뒤 다시 시도하세요.'
MORE["fr"]['The SD card is too full. Make {1} of room and try again.'] = 'La carte SD est trop pleine. Libérez {1} et réessayez.'

# The Rift Store (plugins/appstore, docs/APPSTORE.md): a name, the same in every language.
T['Rift Store'] = ('Rift Store', 'Rift Store', 'Rift Store', 'Rift Store')
MORE["ko"]['Rift Store'] = 'Rift Store'
MORE["fr"]['Rift Store'] = 'Rift Store'
T['The Rift Store could not open.'] = ('La Rift Store no se pudo abrir.', 'Rift Storeを開けませんでした。', 'A Rift Store não pôde abrir.', 'Il Rift Store non si è aperto.')
MORE["ko"]['The Rift Store could not open.'] = 'Rift Store를 열 수 없습니다.'
MORE["fr"]['The Rift Store could not open.'] = "Le Rift Store n'a pas pu s'ouvrir."
T['The Rift Store could not open: {1}'] = ('La Rift Store no se pudo abrir: {1}', 'Rift Storeを開けませんでした: {1}', 'A Rift Store não pôde abrir: {1}', 'Il Rift Store non si è aperto: {1}')
MORE["ko"]['The Rift Store could not open: {1}'] = 'Rift Store를 열 수 없습니다: {1}'
MORE["fr"]['The Rift Store could not open: {1}'] = "Le Rift Store n'a pas pu s'ouvrir : {1}"

def main():
    repo = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
    if not check(repo):
        raise SystemExit(1)
    root = os.path.join(repo, "wii", "lang")
    for i, lang in enumerate(LANGS):
        lines = [
            "# RiftWii menu: %s. Written by tools/lang_source.py; edit the table there." % NAMES[lang],
            "# A copy at sd:/riftwii/lang/%s.po overrides these entries on the Wii." % lang,
            'msgid ""',
            'msgstr "Content-Type: text/plain; charset=UTF-8\\n"',
            "",
        ]
        for msgid, row in T.items():
            lines.append('msgid "%s"' % escape(msgid))
            lines.append('msgstr "%s"' % escape(row[i]))
            lines.append("")
        with open(os.path.join(root, lang + ".po"), "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines))
    for lang, table in MORE.items():
        unknown = [k for k in table if k not in T]
        for k in unknown:
            print("%s: not a msgid of the table:" % lang, k)
        if unknown:
            raise SystemExit(1)
        lines = [
            "# RiftWii menu: %s. Written by tools/lang_source.py; edit the table there." % NAMES[lang],
            "# A copy at sd:/riftwii/lang/%s.po overrides these entries on the Wii." % lang,
            'msgid ""',
            'msgstr "Content-Type: text/plain; charset=UTF-8\\n"',
            "",
        ]
        for msgid in T:
            lines.append('msgid "%s"' % escape(msgid))
            lines.append('msgstr "%s"' % escape(table.get(msgid, "")))
            lines.append("")
        with open(os.path.join(root, lang + ".po"), "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(lines))
        print("%s: %d of %d translated" % (lang, sum(1 for k in T if table.get(k)), len(T)))
    print("%d entries, %d languages" % (len(T), len(LANGS) + len(MORE)))
    # The whole menu face stays in MEM2, so Japanese text must exist in it.
    import menu_font_chars
    japanese = menu_font_chars.japanese_missing_characters()
    if japanese:
        print("wii/lang/ja.po uses %d character(s) missing from wii/font/menu.ttf: %s" %
              (len(japanese), "".join(chr(cp) for cp in japanese[:40])))
        raise SystemExit(1)

    korean = menu_font_chars.korean_missing_characters()
    if korean:
        print("wii/font/korean.ttf lacks required characters: " +
              ", ".join("U+%04X" % cp for cp in korean[:40]))
        raise SystemExit(1)


# Disc slot activity light.
T.update({
    'Disc slot light': ('Luz de la ranura de discos', 'ディスクスロットの光', 'Luz da entrada de discos', 'Luce del vano disco'),
})
KO.update({
    'Disc slot light': '디스크 슬롯 표시등',
})
FR.update({
    'Disc slot light': 'Lumière du lecteur de disques',
})

# GameCube memory card: the real card in slot B, and Settings' card for every game.
T.update({
    'Real card in slot B': ('Tarjeta real en la ranura B', 'スロットBの実物カード', 'Cartão real no slot B', 'Scheda reale nello slot B'),
    'GameCube memory card': ('Tarjeta de memoria de GameCube', 'ゲームキューブのメモリーカード', 'Cartão de memória do GameCube', 'Scheda di memoria GameCube'),
    "The memory card in slot B could not be read. Put it back in, or choose another card on the game's page.": (
        'No se pudo leer la tarjeta de memoria de la ranura B. Vuelve a insertarla o elige otra tarjeta en la página del juego.',
        'スロットBのメモリーカードを読めませんでした。差し直すか、ゲームのページで別のカードを選んでください。',
        'Não foi possível ler o cartão de memória no slot B. Coloque-o de volta ou escolha outro cartão na página do jogo.',
        "Impossibile leggere la scheda di memoria nello slot B. Reinseriscila o scegli un'altra scheda nella pagina del gioco."),
})
KO.update({
    'Real card in slot B': '슬롯 B의 실제 카드',
    'GameCube memory card': '게임큐브 메모리 카드',
    "The memory card in slot B could not be read. Put it back in, or choose another card on the game's page.":
        '슬롯 B의 메모리 카드를 읽을 수 없습니다. 다시 꽂거나 게임 페이지에서 다른 카드를 고르세요.',
})
FR.update({
    'Real card in slot B': 'Carte réelle dans le port B',
    'GameCube memory card': 'Carte mémoire GameCube',
    "The memory card in slot B could not be read. Put it back in, or choose another card on the game's page.":
        "La carte mémoire du port B n'a pas pu être lue. Remettez-la, ou choisissez une autre carte sur la page du jeu.",
})

# GameCube games' Volume boost (runtime/gc/gc_volume.h).
T.update({
    'Volume boost': ('Aumento de volumen', '音量アップ', 'Aumento de volume', 'Aumento del volume'),
    'Louder (+3 dB)': ('Más alto (+3 dB)', '大きく (+3 dB)', 'Mais alto (+3 dB)', 'Più forte (+3 dB)'),
    'Loudest (+6 dB)': ('Aún más alto (+6 dB)', 'もっと大きく (+6 dB)', 'Ainda mais alto (+6 dB)', 'Ancora più forte (+6 dB)'),
})
KO.update({
    'Volume boost': '볼륨 키우기',
    'Louder (+3 dB)': '크게 (+3 dB)',
    'Loudest (+6 dB)': '더 크게 (+6 dB)',
})
FR.update({
    'Volume boost': 'Volume renforcé',
    'Louder (+3 dB)': 'Plus fort (+3 dB)',
    'Loudest (+6 dB)': 'Encore plus fort (+6 dB)',
})

# GameCube memory card: the real card in slot B as the game's slot A.
T.update({
    'Real card in slot B, as slot A': ('Tarjeta real de la ranura B, como ranura A', 'スロットBの実物カードをスロットAとして', 'Cartão real do slot B, como slot A', 'Scheda reale dello slot B, come slot A'),
    'Slot A has no readable memory card. For a card in slot B, choose Real card in slot B, as slot A.': (
        'La ranura A no tiene una tarjeta de memoria legible. Para una tarjeta en la ranura B, elige Tarjeta real de la ranura B, como ranura A.',
        'スロットAに読めるメモリーカードがありません。スロットBのカードを使うには「スロットBの実物カードをスロットAとして」を選んでください。',
        'O slot A não tem um cartão de memória legível. Para um cartão no slot B, escolha Cartão real do slot B, como slot A.',
        'Lo slot A non ha una scheda di memoria leggibile. Per una scheda nello slot B, scegli Scheda reale dello slot B, come slot A.'),
})
KO.update({
    'Real card in slot B, as slot A': '슬롯 B의 실제 카드를 슬롯 A로',
    'Slot A has no readable memory card. For a card in slot B, choose Real card in slot B, as slot A.':
        '슬롯 A에 읽을 수 있는 메모리 카드가 없습니다. 슬롯 B의 카드를 쓰려면 "슬롯 B의 실제 카드를 슬롯 A로"를 고르세요.',
})
FR.update({
    'Real card in slot B, as slot A': 'Carte réelle du port B, comme port A',
    'Slot A has no readable memory card. For a card in slot B, choose Real card in slot B, as slot A.':
        "Le port A n'a pas de carte mémoire lisible. Pour une carte dans le port B, choisissez Carte réelle du port B, comme port A.",
})

# 240p output (#511): Video mode's 240p and the GameCube game page's Picture lines.
T.update({
    "240p is for CRT TVs and pixel art: the game's 480-line picture goes out every other line, progressive, with no flicker. Games that draw fewer lines keep their own picture.": (
        "240p es para televisores CRT y pixel art: la imagen de 480 líneas del juego sale una línea sí y otra no, "
        "progresiva y sin parpadeo. Los juegos que dibujan menos líneas conservan su propia imagen.",
        "240pはブラウン管テレビとドット絵向けです。ゲームの480ラインの画面を1ラインおきに、ちらつきのないプログレッシブで"
        "出力します。ラインの少ないゲームは元の画面のままです。",
        "240p é para TVs de tubo (CRT) e pixel art: a imagem de 480 linhas do jogo sai uma linha sim, outra não, "
        "progressiva e sem cintilação. Jogos que desenham menos linhas mantêm a própria imagem.",
        "240p è per i televisori CRT e la pixel art: l'immagine a 480 righe del gioco esce una riga sì e una no, "
        "progressiva e senza sfarfallio. I giochi che disegnano meno righe mantengono la propria immagine."),
    "GameCube games left on Default get it too.": (
        "Los juegos de GameCube en Predeterminado también lo usan.",
        "「標準」のゲームキューブのゲームにも使われます。",
        "Os jogos de GameCube em Padrão também o usam.",
        "Anche i giochi GameCube su Predefinito lo usano."),
    "Picture lines": ("Líneas de imagen", "映像のライン数", "Linhas da imagem", "Righe dell'immagine"),
})
KO.update({
    "240p is for CRT TVs and pixel art: the game's 480-line picture goes out every other line, progressive, with no flicker. Games that draw fewer lines keep their own picture.":
        "240p는 CRT TV와 도트 그래픽용입니다. 게임의 480라인 화면을 한 줄씩 건너뛰어 깜박임 없는 프로그레시브로 "
        "내보냅니다. 라인이 더 적은 게임은 원래 화면을 유지합니다.",
    "GameCube games left on Default get it too.": "기본값인 게임큐브 게임에도 적용됩니다.",
    "Picture lines": "화면 라인 수",
})
FR.update({
    "240p is for CRT TVs and pixel art: the game's 480-line picture goes out every other line, progressive, with no flicker. Games that draw fewer lines keep their own picture.":
        "Le 240p est pour les téléviseurs cathodiques et le pixel art : l'image de 480 lignes du jeu sort une ligne "
        "sur deux, en progressif et sans scintillement. Les jeux qui dessinent moins de lignes gardent leur image.",
    "GameCube games left on Default get it too.": "Les jeux GameCube sur Par défaut l'utilisent aussi.",
    "Picture lines": "Lignes de l'image",
})

# Leaving a game (#511): HOME only turns the controllers' button combo off.
T.update({
    'Leaving a game': ('Salir de un juego', 'ゲームをやめるとき', 'Sair de um jogo', 'Uscire da un gioco'),
    'HOME or buttons': ('HOME o botones', 'HOMEかボタン', 'HOME ou botões', 'HOME o pulsanti'),
    'HOME only': ('Solo HOME', 'HOMEのみ', 'Só HOME', 'Solo HOME'),
})
KO.update({
    'Leaving a game': '게임 나가기',
    'HOME or buttons': 'HOME 또는 버튼',
    'HOME only': 'HOME만',
})
FR.update({
    'Leaving a game': 'Quitter un jeu',
    'HOME or buttons': 'HOME ou boutons',
    'HOME only': 'HOME seulement',
})

# Leaving a game, HOME only: the GameCube controller card says the buttons are off.
T.update({
    'L, R, Z and Start are off (Settings > Games > Leaving a game): hold HOME on a Wii Remote or a Wii U Pro Controller for two seconds to leave the game.': (
        'L, R, Z y Start están desactivados (Ajustes > Juegos > Salir de un juego): mantén HOME en un mando de Wii o un Wii U Pro Controller dos segundos para salir del juego.',
        'L、R、Z、Startはオフです (設定 > ゲーム > ゲームをやめるとき)。WiiリモコンかWii U ProコントローラーのHOMEを2秒押し続けるとゲームをやめます。',
        'L, R, Z e Start estão desativados (Configurações > Jogos > Sair de um jogo): segure HOME num Wii Remote ou num Wii U Pro Controller por dois segundos para sair do jogo.',
        "L, R, Z e Start sono disattivati (Impostazioni > Giochi > Uscire da un gioco): tieni premuto HOME su un Wii Remote o un Wii U Pro Controller per due secondi per uscire dal gioco."),
})
KO.update({
    'L, R, Z and Start are off (Settings > Games > Leaving a game): hold HOME on a Wii Remote or a Wii U Pro Controller for two seconds to leave the game.': 'L, R, Z, Start는 꺼져 있습니다 (설정 > 게임 > 게임 나가기). Wii 리모컨이나 Wii U Pro 컨트롤러의 HOME을 2초 동안 누르고 있으면 게임을 나갑니다.',
})
FR.update({
    'L, R, Z and Start are off (Settings > Games > Leaving a game): hold HOME on a Wii Remote or a Wii U Pro Controller for two seconds to leave the game.': "L, R, Z et Start sont désactivés (Paramètres > Jeux > Quitter un jeu) : maintenez HOME sur une Wiimote ou une manette Wii U Pro deux secondes pour quitter le jeu.",
})

# CTGP-R's native launch: the failed-launch texts and the Start notes for a version it refuses.
T.update({
    "CTGP-R only starts with the Mario Kart Wii game.": (
        "CTGP-R solo se inicia con el juego Mario Kart Wii.",
        "CTGP-RはMario Kart Wiiでのみ起動できます。",
        "O CTGP-R só inicia com o jogo Mario Kart Wii.",
        "CTGP-R si avvia solo con il gioco Mario Kart Wii."),
    "CTGP-R works with the US, Japanese and European versions of Mario Kart Wii only.": (
        "CTGP-R solo funciona con las versiones estadounidense, japonesa y europea de Mario Kart Wii.",
        "CTGP-Rが使えるのは、Mario Kart Wiiの北米版、日本版、ヨーロッパ版だけです。",
        "O CTGP-R só funciona com as versões americana, japonesa e europeia de Mario Kart Wii.",
        "CTGP-R funziona solo con le versioni americana, giapponese ed europea di Mario Kart Wii."),
    "CTGP-R is not installed on the SD card. Install it with its own installer first.": (
        "CTGP-R no está instalado en la tarjeta SD. Instálalo primero con su propio instalador.",
        "CTGP-RがSDカードにインストールされていません。先にCTGP-R自身のインストーラーでインストールしてください。",
        "O CTGP-R não está instalado no cartão SD. Instale-o primeiro com o instalador do próprio CTGP-R.",
        "CTGP-R non è installato sulla scheda SD. Installalo prima con il suo installer."),
    "This version of CTGP-R can't be started from RiftWii yet. Start CTGP-R from the Homebrew Channel instead.": (
        "Esta versión de CTGP-R todavía no se puede iniciar desde RiftWii. Inicia CTGP-R desde el Homebrew Channel.",
        "このバージョンのCTGP-Rは、まだRiftWiiから起動できません。代わりにHomebrew Channelから起動してください。",
        "Esta versão do CTGP-R ainda não pode ser iniciada pelo RiftWii. Inicie o CTGP-R pelo Homebrew Channel.",
        "Questa versione di CTGP-R non si può ancora avviare da RiftWii. Avvia CTGP-R dall'Homebrew Channel."),
    "CTGP-R could not be started. Its files on the SD card may be damaged or incomplete: install CTGP-R again. The reason is in sd:/riftwii/boot.log.": (
        "No se pudo iniciar CTGP-R. Sus archivos en la tarjeta SD pueden estar dañados o incompletos: vuelve a instalar CTGP-R. El motivo está en sd:/riftwii/boot.log.",
        "CTGP-Rを起動できませんでした。SDカード上のファイルが壊れているか、足りない可能性があります。CTGP-Rをもう一度インストールしてください。理由はsd:/riftwii/boot.logにあります。",
        "Não foi possível iniciar o CTGP-R. Os arquivos dele no cartão SD podem estar danificados ou incompletos: instale o CTGP-R de novo. O motivo está em sd:/riftwii/boot.log.",
        "Impossibile avviare CTGP-R. I suoi file sulla scheda SD potrebbero essere danneggiati o incompleti: reinstalla CTGP-R. Il motivo è in sd:/riftwii/boot.log."),
})
KO.update({
    "CTGP-R only starts with the Mario Kart Wii game.":
        "CTGP-R은 Mario Kart Wii에서만 시작할 수 있습니다.",
    "CTGP-R works with the US, Japanese and European versions of Mario Kart Wii only.":
        "CTGP-R은 Mario Kart Wii의 북미판, 일본판, 유럽판에서만 작동합니다.",
    "CTGP-R is not installed on the SD card. Install it with its own installer first.":
        "CTGP-R이 SD 카드에 설치되어 있지 않습니다. 먼저 CTGP-R 자체 설치 프로그램으로 설치하세요.",
    "This version of CTGP-R can't be started from RiftWii yet. Start CTGP-R from the Homebrew Channel instead.":
        "이 버전의 CTGP-R은 아직 RiftWii에서 시작할 수 없습니다. 대신 홈브류 채널에서 CTGP-R을 시작하세요.",
    "CTGP-R could not be started. Its files on the SD card may be damaged or incomplete: install CTGP-R again. The reason is in sd:/riftwii/boot.log.":
        "CTGP-R을 시작할 수 없습니다. SD 카드의 파일이 손상되었거나 일부가 없을 수 있습니다. CTGP-R을 다시 설치하세요. 이유는 sd:/riftwii/boot.log에 있습니다.",
})
FR.update({
    "CTGP-R only starts with the Mario Kart Wii game.":
        "CTGP-R ne se lance qu'avec le jeu Mario Kart Wii.",
    "CTGP-R works with the US, Japanese and European versions of Mario Kart Wii only.":
        "CTGP-R ne fonctionne qu'avec les versions américaine, japonaise et européenne de Mario Kart Wii.",
    "CTGP-R is not installed on the SD card. Install it with its own installer first.":
        "CTGP-R n'est pas installé sur la carte SD. Installez-le d'abord avec son propre installateur.",
    "This version of CTGP-R can't be started from RiftWii yet. Start CTGP-R from the Homebrew Channel instead.":
        "Cette version de CTGP-R ne peut pas encore être lancée depuis RiftWii. Lancez CTGP-R depuis le Homebrew Channel.",
    "CTGP-R could not be started. Its files on the SD card may be damaged or incomplete: install CTGP-R again. The reason is in sd:/riftwii/boot.log.":
        "CTGP-R n'a pas pu démarrer. Ses fichiers sur la carte SD sont peut-être endommagés ou incomplets : réinstallez CTGP-R. La raison se trouve dans sd:/riftwii/boot.log.",
})

# Settings > Controllers > Calibrate a GameCube controller (#511).
T.update({
    'Calibrate a GameCube controller': ('Calibrar un mando de GameCube', 'ゲームキューブコントローラーの調整', 'Calibrar um controle de GameCube', 'Calibra un controller GameCube'),
    "Wii's GameCube port {1}": ('Puerto de GameCube {1} de la Wii', 'Wiiのゲームキューブ端子{1}', 'Entrada de GameCube {1} do Wii', 'Porta GameCube {1} della Wii'),
    'Adapter port {1}': ('Puerto {1} del adaptador', 'アダプターの端子{1}', 'Entrada {1} do adaptador', "Porta {1} dell'adattatore"),
    'USB controller {1}': ('Mando USB {1}', 'USBコントローラー {1}', 'Controle USB {1}', 'Controller USB {1}'),
    'C stick': ('Palanca C', 'Cスティック', 'Alavanca C', 'Levetta C'),
    'Up': ('Arriba', '上', 'Cima', 'Su'),
    'Down': ('Abajo', '下', 'Baixo', 'Giù'),
    'Left': ('Izquierda', '左', 'Esquerda', 'Sinistra'),
    'Right': ('Derecha', '右', 'Direita', 'Destra'),
    'Calibrate': ('Calibrar', '調整', 'Calibrar', 'Calibra'),
    'Reset to default': ('Restablecer', '初期設定に戻す', 'Restaurar padrão', 'Ripristina'),
    'Dead zone -': ('Zona muerta -', '遊び -', 'Zona morta -', 'Zona morta -'),
    'Dead zone +': ('Zona muerta +', '遊び +', 'Zona morta +', 'Zona morta +'),
    'Dead zone: {1}': ('Zona muerta: {1}', '遊び: {1}', 'Zona morta: {1}', 'Zona morta: {1}'),
    'RiftWii keeps the calibrations of four USB controllers at most. Reset one to make room.': (
        'RiftWii guarda la calibración de cuatro mandos USB como máximo. Restablece uno para hacer sitio.',
        'RiftWiiが保存できるUSBコントローラーの調整は4台までです。1台を初期設定に戻してください。',
        'O RiftWii guarda a calibração de no máximo quatro controles USB. Restaure um para liberar espaço.',
        'RiftWii conserva la calibrazione di quattro controller USB al massimo. Ripristinane uno per fare spazio.'),
    'The SD card could not take the calibration. Is it locked or full?': (
        'No se pudo guardar la calibración en la tarjeta SD. ¿Está bloqueada o llena?',
        'SDカードに調整を保存できませんでした。ロックされているか、いっぱいではありませんか？',
        'Não foi possível salvar a calibração no cartão SD. Ele está travado ou cheio?',
        'Impossibile salvare la calibrazione sulla scheda SD. È bloccata o piena?'),
    'Turn the control stick slowly around its edge two or three times, pushing it into every corner. Then press A.': (
        'Gira la palanca de control despacio por el borde dos o tres veces, llevándola a cada esquina. Luego pulsa A.',
        'コントロールスティックを端に沿ってゆっくり2、3回まわし、すべての角まで倒してください。それからAを押してください。',
        'Gire a alavanca de controle devagar pela borda duas ou três vezes, levando-a a cada canto. Depois aperte A.',
        'Ruota lentamente la levetta di controllo lungo il bordo due o tre volte, spingendola in ogni angolo. Poi premi A.'),
    'Now turn the C stick around its edge the same way. Then press A.': (
        'Ahora gira la palanca C por el borde de la misma forma. Luego pulsa A.',
        '次にCスティックも同じように端に沿ってまわしてください。それからAを押してください。',
        'Agora gire a alavanca C pela borda do mesmo jeito. Depois aperte A.',
        'Ora ruota allo stesso modo la levetta C lungo il bordo. Poi premi A.'),
    'Press L all the way down and let go, then R. Then press A.': (
        'Pulsa L hasta el fondo y suéltalo, luego R. Después pulsa A.',
        'Lを最後まで押してはなし、次にRも同じようにしてください。それからAを押してください。',
        'Aperte L até o fim e solte, depois R. Em seguida aperte A.',
        'Premi L fino in fondo e rilascialo, poi R. Quindi premi A.'),
    'Plug a GameCube controller into the Wii or the adapter, or plug in a USB controller.': (
        'Conecta un mando de GameCube a la Wii o al adaptador, o conecta un mando USB.',
        'ゲームキューブコントローラーをWiiかアダプターに、またはUSBコントローラーをつないでください。',
        'Conecte um controle de GameCube ao Wii ou ao adaptador, ou conecte um controle USB.',
        "Collega un controller GameCube alla Wii o all'adattatore, oppure collega un controller USB."),
    'Press a button on another controller to show it. On the controller, hold Start to calibrate it or B to go back.': (
        'Pulsa un botón de otro mando para verlo. En el mando, mantén Start para calibrarlo o B para volver.',
        'ほかのコントローラーのボタンを押すと表示が切り替わります。コントローラーのStartを長押しで調整、Bを長押しで戻ります。',
        'Aperte um botão de outro controle para vê-lo. No controle, segure Start para calibrá-lo ou B para voltar.',
        "Premi un pulsante di un altro controller per vederlo. Sul controller, tieni premuto Start per calibrarlo o B per tornare indietro."),
    'The controller was unplugged. Nothing was changed.': (
        'Se desconectó el mando. No se cambió nada.',
        'コントローラーが抜かれました。何も変更していません。',
        'O controle foi desconectado. Nada foi alterado.',
        'Il controller è stato scollegato. Non è stato cambiato nulla.'),
    'Reset this controller?': ('¿Restablecer este mando?', 'このコントローラーを初期設定に戻しますか？', 'Restaurar este controle?', 'Ripristinare questo controller?'),
    '{1} goes back to how it is without a calibration: no stretch and no dead zone.': (
        '{1} vuelve a funcionar sin calibración: sin ajuste de alcance y sin zona muerta.',
        '{1}を調整なしの状態に戻します。範囲の補正も遊びもなくなります。',
        '{1} volta a funcionar sem calibração: sem ajuste de alcance e sem zona morta.',
        '{1} torna a funzionare senza calibrazione: nessuna estensione e nessuna zona morta.'),
    'Keep it': ('Mantener', 'そのままにする', 'Manter', 'Mantieni'),
    'Back to default.': ('Restablecido.', '初期設定に戻しました。', 'Padrão restaurado.', 'Ripristinato.'),
    'Calibration canceled. Nothing was changed.': (
        'Calibración cancelada. No se cambió nada.',
        '調整を中止しました。何も変更していません。',
        'Calibração cancelada. Nada foi alterado.',
        'Calibrazione annullata. Non è stato cambiato nulla.'),
    'The stick did not reach every side yet. Keep turning it around its edge.': (
        'La palanca aún no llegó a todos los lados. Sigue girándola por el borde.',
        'スティックがまだすべての方向に届いていません。端に沿ってまわし続けてください。',
        'A alavanca ainda não chegou a todos os lados. Continue girando pela borda.',
        'La levetta non ha ancora raggiunto tutti i lati. Continua a ruotarla lungo il bordo.'),
    'The C stick did not reach every side yet. Keep turning it around its edge.': (
        'La palanca C aún no llegó a todos los lados. Sigue girándola por el borde.',
        'Cスティックがまだすべての方向に届いていません。端に沿ってまわし続けてください。',
        'A alavanca C ainda não chegou a todos os lados. Continue girando pela borda.',
        'La levetta C non ha ancora raggiunto tutti i lati. Continua a ruotarla lungo il bordo.'),
    "Calibrated. GameCube games now get this controller's full range, and Wii games do while a GameCube adapter or USB controller is in use.": (
        'Calibrado. Los juegos de GameCube ya reciben todo el recorrido de este mando, y los de Wii mientras se usa un adaptador de GameCube o un mando USB.',
        '調整しました。ゲームキューブのゲームでこのコントローラーの全範囲が使えます。Wiiのゲームではゲームキューブアダプターか USBコントローラーを使っている間だけ使えます。',
        'Calibrado. Os jogos de GameCube agora recebem todo o alcance deste controle, e os de Wii enquanto um adaptador de GameCube ou um controle USB estiver em uso.',
        "Calibrato. Ora i giochi GameCube ricevono tutta l'escursione di questo controller, e i giochi Wii mentre è in uso un adattatore GameCube o un controller USB."),
    'Stick {1}, {2}   C stick {3}, {4}   L {5}   R {6}': (
        'Palanca {1}, {2}   Palanca C {3}, {4}   L {5}   R {6}',
        'スティック {1}, {2}   Cスティック {3}, {4}   L {5}   R {6}',
        'Alavanca {1}, {2}   Alavanca C {3}, {4}   L {5}   R {6}',
        'Levetta {1}, {2}   Levetta C {3}, {4}   L {5}   R {6}'),
    'not calibrated': ('sin calibrar', '未調整', 'não calibrado', 'non calibrato'),
    'calibrated': ('calibrado', '調整済み', 'calibrado', 'calibrato'),
    'calibrating': ('calibrando', '調整中', 'calibrando', 'calibrazione in corso'),
    'No GameCube controller found': ('No se encontró ningún mando de GameCube', 'ゲームキューブコントローラーが見つかりません', 'Nenhum controle de GameCube encontrado', 'Nessun controller GameCube trovato'),
})
KO.update({
    'Calibrate a GameCube controller': '게임큐브 컨트롤러 보정',
    "Wii's GameCube port {1}": 'Wii 게임큐브 포트 {1}',
    'Adapter port {1}': '어댑터 포트 {1}',
    'USB controller {1}': 'USB 컨트롤러 {1}',
    'C stick': 'C 스틱',
    'Up': '위',
    'Down': '아래',
    'Left': '왼쪽',
    'Right': '오른쪽',
    'Calibrate': '보정',
    'Reset to default': '기본값으로',
    'Dead zone -': '데드존 -',
    'Dead zone +': '데드존 +',
    'Dead zone: {1}': '데드존: {1}',
    'RiftWii keeps the calibrations of four USB controllers at most. Reset one to make room.': 'RiftWii는 USB 컨트롤러 보정을 최대 4개까지 저장합니다. 하나를 기본값으로 되돌리세요.',
    'The SD card could not take the calibration. Is it locked or full?': 'SD 카드에 보정을 저장하지 못했습니다. 잠겨 있거나 가득 찼나요?',
    'Turn the control stick slowly around its edge two or three times, pushing it into every corner. Then press A.': '컨트롤 스틱을 가장자리를 따라 천천히 두세 번 돌리고 모든 모서리까지 밀어 주세요. 그런 다음 A를 누르세요.',
    'Now turn the C stick around its edge the same way. Then press A.': '이제 C 스틱도 같은 방법으로 돌리세요. 그런 다음 A를 누르세요.',
    'Press L all the way down and let go, then R. Then press A.': 'L을 끝까지 눌렀다 놓고, R도 똑같이 하세요. 그런 다음 A를 누르세요.',
    'Plug a GameCube controller into the Wii or the adapter, or plug in a USB controller.': '게임큐브 컨트롤러를 Wii나 어댑터에 꽂거나 USB 컨트롤러를 연결하세요.',
    'Press a button on another controller to show it. On the controller, hold Start to calibrate it or B to go back.': '다른 컨트롤러의 버튼을 누르면 그 컨트롤러가 표시됩니다. 컨트롤러에서 Start를 길게 누르면 보정, B를 길게 누르면 돌아갑니다.',
    'The controller was unplugged. Nothing was changed.': '컨트롤러가 분리되었습니다. 아무것도 바뀌지 않았습니다.',
    'Reset this controller?': '이 컨트롤러를 기본값으로 되돌릴까요?',
    '{1} goes back to how it is without a calibration: no stretch and no dead zone.': '{1}을(를) 보정 없는 상태로 되돌립니다. 범위 보정과 데드존이 없어집니다.',
    'Keep it': '그대로 두기',
    'Back to default.': '기본값으로 되돌렸습니다.',
    'Calibration canceled. Nothing was changed.': '보정을 취소했습니다. 아무것도 바뀌지 않았습니다.',
    'The stick did not reach every side yet. Keep turning it around its edge.': '스틱이 아직 모든 방향에 닿지 않았습니다. 가장자리를 따라 계속 돌리세요.',
    'The C stick did not reach every side yet. Keep turning it around its edge.': 'C 스틱이 아직 모든 방향에 닿지 않았습니다. 가장자리를 따라 계속 돌리세요.',
    "Calibrated. GameCube games now get this controller's full range, and Wii games do while a GameCube adapter or USB controller is in use.": '보정했습니다. 이제 게임큐브 게임에서 이 컨트롤러의 전체 범위를 쓰고, Wii 게임에서는 게임큐브 어댑터나 USB 컨트롤러를 쓰는 동안 씁니다.',
    'Stick {1}, {2}   C stick {3}, {4}   L {5}   R {6}': '스틱 {1}, {2}   C 스틱 {3}, {4}   L {5}   R {6}',
    'not calibrated': '보정 안 됨',
    'calibrated': '보정됨',
    'calibrating': '보정 중',
    'No GameCube controller found': '게임큐브 컨트롤러가 없습니다',
})
FR.update({
    'Calibrate a GameCube controller': 'Calibrer une manette GameCube',
    "Wii's GameCube port {1}": 'Port GameCube {1} de la Wii',
    'Adapter port {1}': "Port {1} de l'adaptateur",
    'USB controller {1}': 'Manette USB {1}',
    'C stick': 'Stick C',
    'Up': 'Haut',
    'Down': 'Bas',
    'Left': 'Gauche',
    'Right': 'Droite',
    'Calibrate': 'Calibrer',
    'Reset to default': 'Réinitialiser',
    'Dead zone -': 'Zone morte -',
    'Dead zone +': 'Zone morte +',
    'Dead zone: {1}': 'Zone morte : {1}',
    'RiftWii keeps the calibrations of four USB controllers at most. Reset one to make room.': "RiftWii garde la calibration de quatre manettes USB au plus. Réinitialisez-en une pour faire de la place.",
    'The SD card could not take the calibration. Is it locked or full?': "La calibration n'a pas pu être enregistrée sur la carte SD. Est-elle verrouillée ou pleine ?",
    'Turn the control stick slowly around its edge two or three times, pushing it into every corner. Then press A.': "Faites tourner lentement le stick le long du bord deux ou trois fois, en le poussant dans chaque coin. Puis appuyez sur A.",
    'Now turn the C stick around its edge the same way. Then press A.': 'Faites maintenant tourner le stick C de la même façon. Puis appuyez sur A.',
    'Press L all the way down and let go, then R. Then press A.': "Enfoncez L jusqu'au bout et relâchez, puis R. Ensuite appuyez sur A.",
    'Plug a GameCube controller into the Wii or the adapter, or plug in a USB controller.': "Branchez une manette GameCube sur la Wii ou l'adaptateur, ou branchez une manette USB.",
    'Press a button on another controller to show it. On the controller, hold Start to calibrate it or B to go back.': "Appuyez sur un bouton d'une autre manette pour l'afficher. Sur la manette, maintenez Start pour la calibrer ou B pour revenir.",
    'The controller was unplugged. Nothing was changed.': "La manette a été débranchée. Rien n'a été changé.",
    'Reset this controller?': 'Réinitialiser cette manette ?',
    '{1} goes back to how it is without a calibration: no stretch and no dead zone.': "{1} revient à son état sans calibration : ni étirement ni zone morte.",
    'Keep it': 'La garder',
    'Back to default.': 'Réinitialisée.',
    'Calibration canceled. Nothing was changed.': "Calibration annulée. Rien n'a été changé.",
    'The stick did not reach every side yet. Keep turning it around its edge.': "Le stick n'a pas encore atteint tous les côtés. Continuez à le faire tourner le long du bord.",
    'The C stick did not reach every side yet. Keep turning it around its edge.': "Le stick C n'a pas encore atteint tous les côtés. Continuez à le faire tourner le long du bord.",
    "Calibrated. GameCube games now get this controller's full range, and Wii games do while a GameCube adapter or USB controller is in use.": "Calibrée. Les jeux GameCube reçoivent maintenant toute la course de cette manette, et les jeux Wii tant qu'un adaptateur GameCube ou une manette USB est utilisé.",
    'Stick {1}, {2}   C stick {3}, {4}   L {5}   R {6}': 'Stick {1}, {2}   Stick C {3}, {4}   L {5}   R {6}',
    'not calibrated': 'non calibrée',
    'calibrated': 'calibrée',
    'calibrating': 'calibration en cours',
    'No GameCube controller found': 'Aucune manette GameCube trouvée',
})

# CTGP-R's native launch cannot keep the RVZ resident reader.
T.update({
    "CTGP-R can't start from an RVZ image. Use a disc, ISO or WBFS instead.": (
        "CTGP-R no puede iniciarse desde una imagen RVZ. Usa un disco, ISO o WBFS.",
        "CTGP-RはRVZ形式では起動できません。ディスク、ISO、WBFSを使ってください。",
        "O CTGP-R não pode iniciar de uma imagem RVZ. Use um disco, ISO ou WBFS.",
        "CTGP-R non può avviarsi da un'immagine RVZ. Usa un disco, ISO o WBFS."),
})
KO.update({
    "CTGP-R can't start from an RVZ image. Use a disc, ISO or WBFS instead.":
        "CTGP-R은 RVZ 이미지에서 시작할 수 없습니다. 디스크, ISO 또는 WBFS를 사용하세요.",
})
FR.update({
    "CTGP-R can't start from an RVZ image. Use a disc, ISO or WBFS instead.":
        "CTGP-R ne peut pas démarrer depuis une image RVZ. Utilisez un disque, un ISO ou un WBFS.",
})

# Settings > Drives > Game folders (#511).
T.update({
    "Game folders": ("Carpetas de juegos", "ゲームのフォルダ", "Pastas de jogos", "Cartelle dei giochi"),
    "Use this folder": ("Usar esta carpeta", "このフォルダを使う", "Usar esta pasta", "Usa questa cartella"),
    "Choose a folder": ("Elige una carpeta", "フォルダを選ぶ", "Escolha uma pasta", "Scegli una cartella"),
    "Open the folder that holds your games, then pick Use this folder.": (
        "Abre la carpeta que tiene tus juegos y elige Usar esta carpeta.",
        "ゲームが入っているフォルダを開いて、「このフォルダを使う」を選んでください。",
        "Abra a pasta que tem os seus jogos e escolha Usar esta pasta.",
        "Apri la cartella che contiene i tuoi giochi, poi scegli Usa questa cartella."),
    "SD card and USB drive": ("Tarjeta SD y unidad USB", "SDカードとUSBドライブ", "Cartão SD e unidade USB", "Scheda SD e unità USB"),
    "Add a folder": ("Añadir una carpeta", "フォルダを追加", "Adicionar uma pasta", "Aggiungi una cartella"),
    "RiftWii always looks for games in wbfs and games. It also looks in these folders, and in the folders inside them. Press a folder to remove it.": (
        "RiftWii siempre busca juegos en wbfs y games. También busca en estas carpetas y en las carpetas que tienen dentro. Pulsa una carpeta para quitarla.",
        "RiftWiiはいつもwbfsとgamesでゲームを探します。ここのフォルダとその中のフォルダも探します。フォルダを押すとなくせます。",
        "O RiftWii sempre procura jogos em wbfs e games. Também procura nestas pastas e nas pastas dentro delas. Aperte uma pasta para removê-la.",
        "RiftWii cerca sempre i giochi in wbfs e games. Cerca anche in queste cartelle e nelle cartelle al loro interno. Premi una cartella per rimuoverla."),
    "Stop looking for games in {1}? The games stay on the drive.": (
        "¿Dejar de buscar juegos en {1}? Los juegos se quedan en la unidad.",
        "{1}でゲームを探すのをやめますか？ゲームはドライブに残ります。",
        "Parar de procurar jogos em {1}? Os jogos continuam na unidade.",
        "Smettere di cercare giochi in {1}? I giochi restano sull'unità."),
    "Removed. Its games leave Home when you leave Settings.": (
        "Quitada. Sus juegos salen de Inicio al salir de Ajustes.",
        "なくしました。設定を出るとそのゲームはホームから消えます。",
        "Removida. Os jogos dela saem do Início quando você sair das Configurações.",
        "Rimossa. I suoi giochi spariscono da Home quando esci dalle Impostazioni."),
    "There are already {1} folders. Remove one to add another.": (
        "Ya hay {1} carpetas. Quita una para añadir otra.",
        "フォルダはもう{1}個あります。追加するには1つなくしてください。",
        "Já há {1} pastas. Remova uma para adicionar outra.",
        "Ci sono già {1} cartelle. Rimuovine una per aggiungerne un'altra."),
    "Added. Its games show on Home when you leave Settings.": (
        "Añadida. Sus juegos aparecen en Inicio al salir de Ajustes.",
        "追加しました。設定を出るとそのゲームがホームに出ます。",
        "Adicionada. Os jogos dela aparecem no Início quando você sair das Configurações.",
        "Aggiunta. I suoi giochi compaiono in Home quando esci dalle Impostazioni."),
    "That folder is in the list already.": (
        "Esa carpeta ya está en la lista.",
        "そのフォルダはもうリストにあります。",
        "Essa pasta já está na lista.",
        "Quella cartella è già nell'elenco."),
    "RiftWii always looks in wbfs and games, so there is no need to add them.": (
        "RiftWii siempre busca en wbfs y games, así que no hace falta añadirlas.",
        "RiftWiiはいつもwbfsとgamesを探すので、追加はいりません。",
        "O RiftWii sempre procura em wbfs e games, então não é preciso adicioná-las.",
        "RiftWii cerca sempre in wbfs e games, quindi non serve aggiungerle."),
    "That folder can't be added. Pick a folder inside the drive with a shorter path, without ; in its name.": (
        "No se puede añadir esa carpeta. Elige una carpeta dentro de la unidad con una ruta más corta, sin ; en el nombre.",
        "そのフォルダは追加できません。ドライブの中の、パスがもっと短く名前に;がないフォルダを選んでください。",
        "Essa pasta não pode ser adicionada. Escolha uma pasta dentro da unidade com um caminho mais curto, sem ; no nome.",
        "Quella cartella non si può aggiungere. Scegli una cartella dentro l'unità con un percorso più corto, senza ; nel nome."),
    "Home looks for games in these folders when you leave Settings.": (
        "Inicio busca juegos en estas carpetas al salir de Ajustes.",
        "設定を出ると、ホームがこれらのフォルダでゲームを探します。",
        "O Início procura jogos nestas pastas quando você sair das Configurações.",
        "Home cerca giochi in queste cartelle quando esci dalle Impostazioni."),
})
KO.update({
    "Game folders": "게임 폴더",
    "Use this folder": "이 폴더 사용",
    "Choose a folder": "폴더 선택",
    "Open the folder that holds your games, then pick Use this folder.": "게임이 들어 있는 폴더를 연 다음 '이 폴더 사용'을 고르세요.",
    "SD card and USB drive": "SD 카드와 USB 드라이브",
    "Add a folder": "폴더 추가",
    "RiftWii always looks for games in wbfs and games. It also looks in these folders, and in the folders inside them. Press a folder to remove it.":
        "RiftWii는 항상 wbfs와 games에서 게임을 찾습니다. 이 폴더들과 그 안의 폴더에서도 찾습니다. 폴더를 누르면 목록에서 뺍니다.",
    "Stop looking for games in {1}? The games stay on the drive.": "{1}에서 게임 찾기를 그만둘까요? 게임은 드라이브에 그대로 남습니다.",
    "Removed. Its games leave Home when you leave Settings.": "뺐습니다. 설정을 나가면 그 게임들이 홈에서 사라집니다.",
    "There are already {1} folders. Remove one to add another.": "폴더가 이미 {1}개 있습니다. 하나를 빼야 더 추가할 수 있습니다.",
    "Added. Its games show on Home when you leave Settings.": "추가했습니다. 설정을 나가면 그 게임들이 홈에 나옵니다.",
    "That folder is in the list already.": "그 폴더는 이미 목록에 있습니다.",
    "RiftWii always looks in wbfs and games, so there is no need to add them.": "RiftWii는 항상 wbfs와 games를 찾으므로 추가할 필요가 없습니다.",
    "That folder can't be added. Pick a folder inside the drive with a shorter path, without ; in its name.": "그 폴더는 추가할 수 없습니다. 드라이브 안에 있고 경로가 더 짧으며 이름에 ;가 없는 폴더를 고르세요.",
    "Home looks for games in these folders when you leave Settings.": "설정을 나가면 홈이 이 폴더들에서 게임을 찾습니다.",
})
FR.update({
    "Game folders": "Dossiers de jeux",
    "Use this folder": "Utiliser ce dossier",
    "Choose a folder": "Choisir un dossier",
    "Open the folder that holds your games, then pick Use this folder.": "Ouvrez le dossier qui contient vos jeux, puis choisissez Utiliser ce dossier.",
    "SD card and USB drive": "Carte SD et stockage USB",
    "Add a folder": "Ajouter un dossier",
    "RiftWii always looks for games in wbfs and games. It also looks in these folders, and in the folders inside them. Press a folder to remove it.":
        "RiftWii cherche toujours les jeux dans wbfs et games. Il cherche aussi dans ces dossiers et dans les dossiers qu'ils contiennent. Appuyez sur un dossier pour le retirer.",
    "Stop looking for games in {1}? The games stay on the drive.": "Ne plus chercher de jeux dans {1} ? Les jeux restent sur le support.",
    "Removed. Its games leave Home when you leave Settings.": "Retiré. Ses jeux quittent l'Accueil quand vous quittez les Paramètres.",
    "There are already {1} folders. Remove one to add another.": "Il y a déjà {1} dossiers. Retirez-en un pour en ajouter un autre.",
    "Added. Its games show on Home when you leave Settings.": "Ajouté. Ses jeux apparaissent sur l'Accueil quand vous quittez les Paramètres.",
    "That folder is in the list already.": "Ce dossier est déjà dans la liste.",
    "RiftWii always looks in wbfs and games, so there is no need to add them.": "RiftWii cherche toujours dans wbfs et games, inutile de les ajouter.",
    "That folder can't be added. Pick a folder inside the drive with a shorter path, without ; in its name.": "Ce dossier ne peut pas être ajouté. Choisissez un dossier à l'intérieur du support avec un chemin plus court, sans ; dans son nom.",
    "Home looks for games in these folders when you leave Settings.": "L'Accueil cherche des jeux dans ces dossiers quand vous quittez les Paramètres.",
})

# GameCube named memory cards (#511).
T.update({
    "Named: {1}": ("Con nombre: {1}", "名前付き: {1}", "Com nome: {1}", "Con nome: {1}"),
    "Name the new card": ("Ponle nombre a la tarjeta nueva", "新しいカードの名前", "Dê um nome ao cartão novo", "Dai un nome alla nuova scheda"),
    "New card": ("Tarjeta nueva", "新しいカード", "Cartão novo", "Nuova scheda"),
    "Other kinds of card": ("Otros tipos de tarjeta", "ほかの種類のカード", "Outros tipos de cartão", "Altri tipi di scheda"),
    "A new, empty card. It is made the first time a game uses it.": ("Una tarjeta nueva y vacía. Se crea la primera vez que un juego la usa.", "新しい空のカードです。ゲームが初めて使うときに作られます。", "Um cartão novo e vazio. Ele é criado na primeira vez que um jogo o usa.", "Una scheda nuova e vuota. Viene creata la prima volta che un gioco la usa."),
    "Named cards are kept in {1}. Give one to several games, or several to one game.": ("Las tarjetas con nombre se guardan en {1}. Dale una a varios juegos, o varias a un juego.", "名前付きカードは{1}にあります。1枚を複数のゲームで使っても、1つのゲームで何枚も使ってもかまいません。", "Os cartões com nome ficam em {1}. Dê um a vários jogos, ou vários a um jogo.", "Le schede con nome sono in {1}. Danne una a più giochi, o più di una a un gioco."),
    "Named cards": ("Tarjetas con nombre", "名前付きカード一覧", "Cartões com nome", "Schede con nome"),
    "Japanese games' cards": ("Tarjetas de juegos japoneses", "日本のゲームのカード", "Cartões de jogos japoneses", "Schede dei giochi giapponesi"),
    "Cards for this game's region": ("Tarjetas para la región de este juego", "このゲームの地域のカード", "Cartões da região deste jogo", "Schede per la regione di questo gioco"),
    "Use 1 to {1} letters, digits, spaces, - or ' for a card's name.": ("Usa de 1 a {1} letras, dígitos, espacios, - o ' para el nombre de la tarjeta.", "カードの名前には、英字、数字、スペース、-、'を1〜{1}文字使ってください。", "Use de 1 a {1} letras, dígitos, espaços, - ou ' no nome do cartão.", "Usa da 1 a {1} lettere, cifre, spazi, - o ' per il nome della scheda."),
})
KO.update({
    "Named: {1}": "이름: {1}",
    "Name the new card": "새 카드 이름",
    "New card": "새 카드",
    "Other kinds of card": "다른 종류의 카드",
    "A new, empty card. It is made the first time a game uses it.": "새 빈 카드입니다. 게임이 처음 사용할 때 만들어집니다.",
    "Named cards are kept in {1}. Give one to several games, or several to one game.": "이름 있는 카드는 {1}에 있습니다. 한 장을 여러 게임에, 또는 여러 장을 한 게임에 쓸 수 있습니다.",
    "Named cards": "이름 있는 카드 목록",
    "Japanese games' cards": "일본 게임용 카드",
    "Cards for this game's region": "이 게임 지역용 카드",
    "Use 1 to {1} letters, digits, spaces, - or ' for a card's name.": "카드 이름에는 영문자, 숫자, 공백, -, '를 1~{1}자 사용하세요.",
})
FR.update({
    "Named: {1}": "Nommée : {1}",
    "Name the new card": "Nommez la nouvelle carte",
    "New card": "Nouvelle carte",
    "Other kinds of card": "Autres types de carte",
    "A new, empty card. It is made the first time a game uses it.": "Une carte neuve et vide. Elle est créée la première fois qu'un jeu l'utilise.",
    "Named cards are kept in {1}. Give one to several games, or several to one game.": "Les cartes nommées sont dans {1}. Donnez-en une à plusieurs jeux, ou plusieurs à un jeu.",
    "Named cards": "Cartes nommées",
    "Japanese games' cards": "Cartes des jeux japonais",
    "Cards for this game's region": "Cartes pour la région de ce jeu",
    "Use 1 to {1} letters, digits, spaces, - or ' for a card's name.": "Utilisez de 1 à {1} lettres, chiffres, espaces, - ou ' pour le nom de la carte.",
})

# Restoring a named memory card (#511).
T.update({
    "Press A to put this named memory card back to how it was then, for every game that uses it.": ("Pulsa A para devolver esta tarjeta de memoria con nombre a como estaba entonces, para todos los juegos que la usan.", "Aを押すと、この名前付きメモリーカードをその時の状態にもどします。使っているすべてのゲームに反映されます。", "Aperte A para voltar este cartão de memória com nome a como estava então, para todos os jogos que o usam.", "Premi A per riportare questa scheda di memoria con nome com'era allora, per tutti i giochi che la usano."),
    "Every save on this named memory card goes back to how it was on {1}. How they are now is kept as a copy first, so you can come back to them.": ("Todas las partidas de esta tarjeta de memoria con nombre vuelven a como estaban el {1}. Su estado actual se guarda antes como copia, para que puedas volver a él.", "この名前付きメモリーカードのすべてのセーブが{1}の状態にもどります。今の状態は先にコピーとして残すので、あとでもどせます。", "Todos os dados deste cartão de memória com nome voltam a como estavam em {1}. Como estão agora é guardado antes como cópia, para você poder voltar a eles.", "Tutti i salvataggi di questa scheda di memoria con nome tornano com'erano il {1}. Come sono ora viene prima conservato in una copia, così puoi tornarci."),
})
KO.update({
    "Press A to put this named memory card back to how it was then, for every game that uses it.": "A를 누르면 이 이름 있는 메모리 카드를 그때 상태로 되돌립니다. 이 카드를 쓰는 모든 게임에 적용됩니다.",
    "Every save on this named memory card goes back to how it was on {1}. How they are now is kept as a copy first, so you can come back to them.": "이 이름 있는 메모리 카드의 모든 저장 데이터가 {1} 상태로 되돌아갑니다. 지금 상태는 먼저 사본으로 보관하므로 다시 되돌릴 수 있습니다.",
})
FR.update({
    "Press A to put this named memory card back to how it was then, for every game that uses it.": "Appuyez sur A pour remettre cette carte mémoire nommée dans l'état d'alors, pour tous les jeux qui l'utilisent.",
    "Every save on this named memory card goes back to how it was on {1}. How they are now is kept as a copy first, so you can come back to them.": "Toutes les sauvegardes de cette carte mémoire nommée reviennent à leur état du {1}. Leur état actuel est d'abord gardé en copie, pour que vous puissiez y revenir.",
})

# Named memory cards on the Saves page (#511).
T.update({
    "A named memory card is made the first time a game that uses it starts: {1}.": ("Una tarjeta de memoria con nombre se crea la primera vez que se inicia un juego que la usa: {1}.", "名前付きメモリーカードは、それを使うゲームを初めて始めたときに作られます: {1}。", "Um cartão de memória com nome é criado na primeira vez que um jogo que o usa é iniciado: {1}.", "Una scheda di memoria con nome viene creata la prima volta che si avvia un gioco che la usa: {1}."),
    "Go back to how this named memory card was on a day you pick, for every game that uses it.": ("Vuelve a como estaba esta tarjeta de memoria con nombre el día que elijas, para todos los juegos que la usan.", "この名前付きメモリーカードを、選んだ日の状態にもどします。使っているすべてのゲームに反映されます。", "Volte este cartão de memória com nome a como estava no dia que você escolher, para todos os jogos que o usam.", "Riporta questa scheda di memoria con nome a com'era nel giorno che scegli, per tutti i giochi che la usano."),
})
KO.update({
    "A named memory card is made the first time a game that uses it starts: {1}.": "이름 있는 메모리 카드는 그 카드를 쓰는 게임을 처음 시작할 때 만들어집니다: {1}.",
    "Go back to how this named memory card was on a day you pick, for every game that uses it.": "이 이름 있는 메모리 카드를 고른 날의 상태로 되돌립니다. 이 카드를 쓰는 모든 게임에 적용됩니다.",
})
FR.update({
    "A named memory card is made the first time a game that uses it starts: {1}.": "Une carte mémoire nommée est créée la première fois qu'un jeu qui l'utilise démarre : {1}.",
    "Go back to how this named memory card was on a day you pick, for every game that uses it.": "Remettez cette carte mémoire nommée dans son état du jour choisi, pour tous les jeux qui l'utilisent.",
})

# Named memory cards: where Other kinds of card goes (#511).
T.update({
    "Switches this game to {1}. Back keeps the card it has.": ("Cambia este juego a {1}. Atrás mantiene la tarjeta que tiene.", "このゲームを {1} に切り替えます。もどるで今のカードのままです。", "Troca este jogo para {1}. Voltar mantém o cartão que ele tem.", "Passa questo gioco a {1}. Indietro mantiene la scheda che ha."),
})
KO.update({
    "Switches this game to {1}. Back keeps the card it has.": "이 게임을 {1}(으)로 바꿉니다. 뒤로를 누르면 지금 카드를 그대로 씁니다.",
})
FR.update({
    "Switches this game to {1}. Back keeps the card it has.": "Passe ce jeu sur {1}. Retour garde la carte qu'il a.",
})

# CTGP-R's save folder on the card, on the game page's Saves row.
T.update({
    "CTGP-R keeps its save on the SD card, in {1}. The Wii's save is copied in when the folder has none.": ("CTGP-R guarda su partida en la tarjeta SD, en {1}. La partida de la Wii se copia si la carpeta no tiene ninguna.", "CTGP-Rはセーブを SDカードの {1} に保存します。フォルダにセーブがないときは、Wiiのセーブがコピーされます。", "O CTGP-R guarda o save no cartão SD, em {1}. O save do Wii é copiado se a pasta não tiver nenhum.", "CTGP-R salva sulla scheda SD, in {1}. Il salvataggio della Wii viene copiato se la cartella non ne ha."),
})
KO.update({
    "CTGP-R keeps its save on the SD card, in {1}. The Wii's save is copied in when the folder has none.": "CTGP-R은 세이브 데이터를 SD 카드의 {1}에 저장합니다. 폴더에 세이브 데이터가 없으면 Wii의 세이브 데이터가 복사됩니다.",
})
FR.update({
    "CTGP-R keeps its save on the SD card, in {1}. The Wii's save is copied in when the folder has none.": "CTGP-R garde sa sauvegarde sur la carte SD, dans {1}. La sauvegarde de la Wii y est copiée si le dossier n'en a pas.",
})


# CTGP-R's updater, run by RiftWii before the game starts (docs/PLUGINS.md, "The ctgpupd plugin").
T.update({
    "CTGP-R update": ("Actualización de CTGP-R", "CTGP-Rの更新", "Atualização do CTGP-R", "Aggiornamento di CTGP-R"),
    "Updating CTGP-R": ("Actualizando CTGP-R", "CTGP-Rを更新中", "Atualizando o CTGP-R", "Aggiornamento di CTGP-R"),
    "CTGP-R update failed": ("Error al actualizar CTGP-R", "CTGP-Rの更新に失敗しました",
                             "Falha na atualização do CTGP-R", "Aggiornamento di CTGP-R non riuscito"),
    "The update could not be installed: {1}. CTGP-R starts without it.": (
        "No se pudo instalar la actualización: {1}. CTGP-R empezará sin ella.",
        "更新をインストールできませんでした: {1}。CTGP-Rは更新なしで起動します。",
        "Não foi possível instalar a atualização: {1}. O CTGP-R vai começar sem ela.",
        "Impossibile installare l'aggiornamento: {1}. CTGP-R partirà senza."),
    # An update that failed and could not be taken back out of the pack:
    # the launch tries the undo again first (CtgpUndoWaiting).
    "The update could not be installed: {1}.": (
        "No se pudo instalar la actualización: {1}.",
        "更新をインストールできませんでした: {1}。",
        "Não foi possível instalar a atualização: {1}.",
        "Impossibile installare l'aggiornamento: {1}."),
    "CTGP-R's hash lists were updated, but the next update could not be installed: {1}.": (
        "Se han actualizado las listas de hashes de CTGP-R, pero no se ha podido instalar la siguiente actualización: {1}.",
        "CTGP-Rのハッシュリストは更新されましたが、次の更新はインストールできませんでした: {1}。",
        "As listas de hashes do CTGP-R foram atualizadas, mas não foi possível instalar a atualização seguinte: {1}.",
        "Gli elenchi di hash di CTGP-R sono stati aggiornati, ma non è stato possibile installare l'aggiornamento successivo: {1}."),
    "CTGP-R was updated to {1}, but the next update could not be installed: {2}.": (
        "CTGP-R se ha actualizado a {1}, pero no se ha podido instalar la siguiente actualización: {2}.",
        "CTGP-Rは{1}に更新されましたが、次の更新はインストールできませんでした: {2}。",
        "O CTGP-R foi atualizado para {1}, mas não foi possível instalar a atualização seguinte: {2}.",
        "CTGP-R è stato aggiornato a {1}, ma non è stato possibile installare l'aggiornamento successivo: {2}."),
    "What it changed could not be put back yet. RiftWii tries again before CTGP-R starts, and CTGP-R starts only once that works.": (
        "Lo que cambió aún no se ha podido deshacer. RiftWii lo intentará de nuevo antes de iniciar CTGP-R, y CTGP-R solo se inicia cuando lo consiga.",
        "変更された部分はまだ元に戻せていません。RiftWiiはCTGP-Rを起動する前にもう一度試し、元に戻せたときだけCTGP-Rを起動します。",
        "O que ela alterou ainda não pôde ser desfeito. O RiftWii tenta de novo antes de iniciar o CTGP-R, e o CTGP-R só inicia quando isso funcionar.",
        "Le modifiche non è stato ancora possibile annullarle. RiftWii riprova prima di avviare CTGP-R, e CTGP-R si avvia solo quando ci riesce."),
})
KO.update({
    "CTGP-R update": "CTGP-R 업데이트",
    "Updating CTGP-R": "CTGP-R 업데이트 중",
    "CTGP-R update failed": "CTGP-R 업데이트 실패",
    "The update could not be installed: {1}. CTGP-R starts without it.":
        "업데이트를 설치할 수 없습니다: {1}. CTGP-R은 업데이트 없이 시작합니다.",
    "The update could not be installed: {1}.":
        "업데이트를 설치할 수 없습니다: {1}.",
    "CTGP-R's hash lists were updated, but the next update could not be installed: {1}.":
        "CTGP-R의 해시 목록이 업데이트되었지만 다음 업데이트를 설치할 수 없었습니다: {1}.",
    "CTGP-R was updated to {1}, but the next update could not be installed: {2}.":
        "CTGP-R이 {1}(으)로 업데이트되었지만 다음 업데이트를 설치할 수 없었습니다: {2}.",
    "What it changed could not be put back yet. RiftWii tries again before CTGP-R starts, and CTGP-R starts only once that works.":
        "변경된 내용을 아직 되돌리지 못했습니다. RiftWii가 CTGP-R을 시작하기 전에 다시 시도하며, 되돌리는 데 성공해야 CTGP-R이 시작됩니다.",
})
FR.update({
    "CTGP-R update": "Mise à jour de CTGP-R",
    "Updating CTGP-R": "Mise à jour de CTGP-R",
    "CTGP-R update failed": "Échec de la mise à jour de CTGP-R",
    "The update could not be installed: {1}. CTGP-R starts without it.":
        "Impossible d'installer la mise à jour : {1}. CTGP-R démarre sans elle.",
    "The update could not be installed: {1}.":
        "Impossible d'installer la mise à jour : {1}.",
    "CTGP-R's hash lists were updated, but the next update could not be installed: {1}.":
        "Les listes de hachages de CTGP-R ont été mises à jour, mais la mise à jour suivante n'a pas pu être installée : {1}.",
    "CTGP-R was updated to {1}, but the next update could not be installed: {2}.":
        "CTGP-R a été mis à jour vers {1}, mais la mise à jour suivante n'a pas pu être installée : {2}.",
    "What it changed could not be put back yet. RiftWii tries again before CTGP-R starts, and CTGP-R starts only once that works.":
        "Ce qu'elle a modifié n'a pas encore pu être annulé. RiftWii réessaie avant de démarrer CTGP-R, et CTGP-R ne démarre qu'une fois l'annulation réussie.",
})

# RiftWii's own CTGP-R update check and download, and the undo of an
# interrupted update.
T.update({
    "Checking for a CTGP-R update...": ("Buscando una actualización de CTGP-R...", "CTGP-Rの更新を確認しています...",
                                        "Procurando uma atualização do CTGP-R...", "Ricerca di un aggiornamento di CTGP-R..."),
    "The update could not be downloaded: {1}. CTGP-R starts without it.": (
        "No se pudo descargar la actualización: {1}. CTGP-R empezará sin ella.",
        "更新をダウンロードできませんでした: {1}。CTGP-Rは更新なしで起動します。",
        "Não foi possível baixar a atualização: {1}. O CTGP-R vai começar sem ela.",
        "Impossibile scaricare l'aggiornamento: {1}. CTGP-R partirà senza."),
    "An earlier CTGP-R update was interrupted and could not be undone: {1}. Install CTGP-R again with its own installer, then delete update-journal.bin and update-journal-jelly.bin from the ctgpr folder on the SD card.": (
        "Una actualización anterior de CTGP-R se interrumpió y no se pudo deshacer: {1}. Vuelve a instalar CTGP-R con su propio instalador y después borra update-journal.bin y update-journal-jelly.bin de la carpeta ctgpr de la tarjeta SD.",
        "以前のCTGP-Rの更新が中断され、元に戻せませんでした: {1}。CTGP-R専用のインストーラーで再インストールしてから、SDカードのctgprフォルダーにあるupdate-journal.binとupdate-journal-jelly.binを削除してください。",
        "Uma atualização anterior do CTGP-R foi interrompida e não pôde ser desfeita: {1}. Instale o CTGP-R de novo com o instalador dele e depois apague update-journal.bin e update-journal-jelly.bin da pasta ctgpr do cartão SD.",
        "Un aggiornamento precedente di CTGP-R è stato interrotto e non è stato possibile annullarlo: {1}. Reinstalla CTGP-R con il suo programma di installazione, poi elimina update-journal.bin e update-journal-jelly.bin dalla cartella ctgpr della scheda SD."),
    "The CTGP-R update on the SD card can't be used ({1}), so it was set aside.": (
        "La actualización de CTGP-R de la tarjeta SD no se puede usar ({1}), así que se ha apartado.",
        "SDカードのCTGP-Rの更新は使用できないため（{1}）、別に移しました。",
        "A atualização do CTGP-R no cartão SD não pode ser usada ({1}), então foi deixada de lado.",
        "L'aggiornamento di CTGP-R sulla scheda SD non può essere usato ({1}), quindi è stato messo da parte."),
    "The CTGP-R update on the SD card is for version {1}, but CTGP-R {2} is installed, so it was set aside.": (
        "La actualización de CTGP-R de la tarjeta SD es para la versión {1}, pero está instalado CTGP-R {2}, así que se ha apartado.",
        "SDカードのCTGP-Rの更新はバージョン{1}用ですが、インストールされているのはCTGP-R {2}のため、別に移しました。",
        "A atualização do CTGP-R no cartão SD é para a versão {1}, mas o CTGP-R {2} está instalado, então foi deixada de lado.",
        "L'aggiornamento di CTGP-R sulla scheda SD è per la versione {1}, ma è installato CTGP-R {2}, quindi è stato messo da parte."),    "The CTGP-R update on the SD card can't be used ({1}), and it could not be moved aside. CTGP-R starts without it.": (
        "La actualización de CTGP-R de la tarjeta SD no se puede usar ({1}) y no se ha podido apartar. CTGP-R se inicia sin ella.",
        "SDカードのCTGP-Rの更新は使用できず（{1}）、別に移すこともできませんでした。CTGP-Rは更新なしで起動します。",
        "A atualização do CTGP-R no cartão SD não pode ser usada ({1}) e não foi possível deixá-la de lado. O CTGP-R inicia sem ela.",
        "L'aggiornamento di CTGP-R sulla scheda SD non può essere usato ({1}) e non è stato possibile metterlo da parte. CTGP-R si avvia senza."),
    "The CTGP-R update on the SD card is already installed, but it could not be moved aside. CTGP-R starts now.": (
        "La actualización de CTGP-R de la tarjeta SD ya está instalada, pero no se ha podido apartar. CTGP-R se inicia ahora.",
        "SDカードのCTGP-Rの更新はすでにインストールされていますが、別に移せませんでした。CTGP-Rを起動します。",
        "A atualização do CTGP-R no cartão SD já está instalada, mas não foi possível deixá-la de lado. O CTGP-R inicia agora.",
        "L'aggiornamento di CTGP-R sulla scheda SD è già installato, ma non è stato possibile metterlo da parte. CTGP-R si avvia ora."),
    "The CTGP-R update on the SD card is for version {1}, but CTGP-R {2} is installed, and it could not be moved aside. CTGP-R starts without it.": (
        "La actualización de CTGP-R de la tarjeta SD es para la versión {1}, pero está instalado CTGP-R {2}, y no se ha podido apartar. CTGP-R se inicia sin ella.",
        "SDカードのCTGP-Rの更新はバージョン{1}用ですが、インストールされているのはCTGP-R {2}で、別に移すこともできませんでした。CTGP-Rは更新なしで起動します。",
        "A atualização do CTGP-R no cartão SD é para a versão {1}, mas o CTGP-R {2} está instalado, e não foi possível deixá-la de lado. O CTGP-R inicia sem ela.",
        "L'aggiornamento di CTGP-R sulla scheda SD è per la versione {1}, ma è installato CTGP-R {2}, e non è stato possibile metterlo da parte. CTGP-R si avvia senza."),    "Less than a minute left": ("Queda menos de un minuto", "残り1分未満", "Falta menos de um minuto", "Manca meno di un minuto"),
    "About a minute left": ("Queda aproximadamente un minuto", "残り約1分", "Falta cerca de um minuto", "Manca circa un minuto"),
    "About {1} minutes left": ("Quedan aproximadamente {1} minutos", "残り約{1}分", "Faltam cerca de {1} minutos", "Mancano circa {1} minuti"),
})
KO.update({
    "Checking for a CTGP-R update...": "CTGP-R 업데이트를 확인하는 중...",
    "The update could not be downloaded: {1}. CTGP-R starts without it.":
        "업데이트를 다운로드할 수 없습니다: {1}. CTGP-R은 업데이트 없이 시작합니다.",
    "An earlier CTGP-R update was interrupted and could not be undone: {1}. Install CTGP-R again with its own installer, then delete update-journal.bin and update-journal-jelly.bin from the ctgpr folder on the SD card.":
        "이전 CTGP-R 업데이트가 중단되었고 되돌릴 수 없습니다: {1}. CTGP-R 설치 프로그램으로 다시 설치한 다음, SD 카드의 ctgpr 폴더에서 update-journal.bin과 update-journal-jelly.bin을 삭제하세요.",
    "The CTGP-R update on the SD card can't be used ({1}), so it was set aside.":
        "SD 카드의 CTGP-R 업데이트를 사용할 수 없어서({1}) 따로 옮겼습니다.",
    "The CTGP-R update on the SD card is for version {1}, but CTGP-R {2} is installed, so it was set aside.":
        "SD 카드의 CTGP-R 업데이트는 {1} 버전용이지만 설치된 것은 CTGP-R {2}이라서 따로 옮겼습니다.",    "The CTGP-R update on the SD card can't be used ({1}), and it could not be moved aside. CTGP-R starts without it.":
        "SD 카드의 CTGP-R 업데이트를 사용할 수 없고({1}) 따로 옮길 수도 없었습니다. CTGP-R은 업데이트 없이 시작합니다.",
    "The CTGP-R update on the SD card is already installed, but it could not be moved aside. CTGP-R starts now.":
        "SD 카드의 CTGP-R 업데이트는 이미 설치되어 있지만 따로 옮길 수 없었습니다. CTGP-R을 시작합니다.",
    "The CTGP-R update on the SD card is for version {1}, but CTGP-R {2} is installed, and it could not be moved aside. CTGP-R starts without it.":
        "SD 카드의 CTGP-R 업데이트는 {1} 버전용이지만 설치된 것은 CTGP-R {2}이고, 따로 옮길 수도 없었습니다. CTGP-R은 업데이트 없이 시작합니다.",    "Less than a minute left":
        "1분 미만 남음",
    "About a minute left":
        "약 1분 남음",
    "About {1} minutes left":
        "약 {1}분 남음",
})
FR.update({
    "Checking for a CTGP-R update...": "Recherche d'une mise à jour de CTGP-R...",
    "The update could not be downloaded: {1}. CTGP-R starts without it.":
        "Impossible de télécharger la mise à jour : {1}. CTGP-R démarre sans elle.",
    "An earlier CTGP-R update was interrupted and could not be undone: {1}. Install CTGP-R again with its own installer, then delete update-journal.bin and update-journal-jelly.bin from the ctgpr folder on the SD card.":
        "Une mise à jour précédente de CTGP-R a été interrompue et n'a pas pu être annulée : {1}. Réinstallez CTGP-R avec son propre programme d'installation, puis supprimez update-journal.bin et update-journal-jelly.bin du dossier ctgpr de la carte SD.",
    "The CTGP-R update on the SD card can't be used ({1}), so it was set aside.":
        "La mise à jour de CTGP-R sur la carte SD est inutilisable ({1}) : elle a été mise de côté.",
    "The CTGP-R update on the SD card is for version {1}, but CTGP-R {2} is installed, so it was set aside.":
        "La mise à jour de CTGP-R sur la carte SD est pour la version {1}, mais CTGP-R {2} est installé : elle a été mise de côté.",    "The CTGP-R update on the SD card can't be used ({1}), and it could not be moved aside. CTGP-R starts without it.":
        "La mise à jour de CTGP-R sur la carte SD est inutilisable ({1}) et n'a pas pu être mise de côté. CTGP-R démarre sans elle.",
    "The CTGP-R update on the SD card is already installed, but it could not be moved aside. CTGP-R starts now.":
        "La mise à jour de CTGP-R sur la carte SD est déjà installée, mais elle n'a pas pu être mise de côté. CTGP-R démarre.",
    "The CTGP-R update on the SD card is for version {1}, but CTGP-R {2} is installed, and it could not be moved aside. CTGP-R starts without it.":
        "La mise à jour de CTGP-R sur la carte SD est pour la version {1}, mais CTGP-R {2} est installé, et elle n'a pas pu être mise de côté. CTGP-R démarre sans elle.",    "Less than a minute left":
        "Moins d'une minute restante",
    "About a minute left":
        "Environ une minute restante",
    "About {1} minutes left":
        "Environ {1} minutes restantes",
})

T.update({
    'A CTGP-R update is available. Update CTGP-R to the latest version now? The first update is {1} MB; there may be more after it.': ('Hay una actualización de CTGP-R. ¿Actualizar CTGP-R a la última versión ahora? La primera actualización ocupa {1} MB; puede haber más después.', 'CTGP-Rの更新があります。今すぐCTGP-Rを最新版に更新しますか? 最初の更新は{1} MBで、その後にもまだあるかもしれません。', 'Há uma atualização do CTGP-R. Atualizar o CTGP-R para a versão mais recente agora? A primeira atualização tem {1} MB; pode haver mais depois dela.', "È disponibile un aggiornamento di CTGP-R. Aggiornare ora CTGP-R all'ultima versione? Il primo aggiornamento è di {1} MB; potrebbero essercene altri dopo."),
    'A CTGP-R update is ready. Update CTGP-R to the latest version now?': ('Hay una actualización de CTGP-R lista. ¿Actualizar CTGP-R a la última versión ahora?', 'CTGP-Rの更新の準備ができています。今すぐCTGP-Rを最新版に更新しますか?', 'Uma atualização do CTGP-R está pronta. Atualizar o CTGP-R para a versão mais recente agora?', "Un aggiornamento di CTGP-R è pronto. Aggiornare ora CTGP-R all'ultima versione?"),
    'CTGP-R was updated to {1}, but the next update could not be installed: {2}. CTGP-R starts now.': ('CTGP-R se ha actualizado a {1}, pero no se ha podido instalar la siguiente actualización: {2}. CTGP-R se inicia ahora.', 'CTGP-Rは{1}に更新されましたが、次の更新はインストールできませんでした: {2}。CTGP-Rを起動します。', 'O CTGP-R foi atualizado para {1}, mas não foi possível instalar a atualização seguinte: {2}. O CTGP-R inicia agora.', "CTGP-R è stato aggiornato a {1}, ma non è stato possibile installare l'aggiornamento successivo: {2}. CTGP-R si avvia ora."),
    'CTGP-R was updated to {1}. CTGP-R starts now.': ('CTGP-R se ha actualizado a {1}. CTGP-R se inicia ahora.', 'CTGP-Rは{1}に更新されました。CTGP-Rを起動します。', 'O CTGP-R foi atualizado para {1}. O CTGP-R inicia agora.', 'CTGP-R è stato aggiornato a {1}. CTGP-R si avvia ora.'),
    "CTGP-R's hash lists were updated, but the next update could not be installed: {1}. CTGP-R starts now.": ('Se han actualizado las listas de hashes de CTGP-R, pero no se ha podido instalar la siguiente actualización: {1}. CTGP-R se inicia ahora.', 'CTGP-Rのハッシュリストは更新されましたが、次の更新はインストールできませんでした: {1}。CTGP-Rを起動します。', 'As listas de hashes do CTGP-R foram atualizadas, mas não foi possível instalar a atualização seguinte: {1}. O CTGP-R inicia agora.', "Gli elenchi di hash di CTGP-R sono stati aggiornati, ma non è stato possibile installare l'aggiornamento successivo: {1}. CTGP-R si avvia ora."),
    "CTGP-R's hash lists were updated. CTGP-R starts now.": ('Se han actualizado las listas de hashes de CTGP-R. CTGP-R se inicia ahora.', 'CTGP-Rのハッシュリストが更新されました。CTGP-Rを起動します。', 'As listas de hashes do CTGP-R foram atualizadas. O CTGP-R inicia agora.', 'Gli elenchi di hash di CTGP-R sono stati aggiornati. CTGP-R si avvia ora.'),
    'File {1} of {2}': ('Archivo {1} de {2}', 'ファイル {1}/{2}', 'Ficheiro {1} de {2}', 'File {1} di {2}'),
    'Update {1}: CTGP-R {2} to {3}': ('Actualización {1}: CTGP-R {2} a {3}', '更新 {1}: CTGP-R {2}から{3}へ', 'Atualização {1}: CTGP-R {2} para {3}', 'Aggiornamento {1}: CTGP-R da {2} a {3}'),
    "Update {1}: CTGP-R's hash lists": ('Actualización {1}: listas de hashes de CTGP-R', '更新 {1}: CTGP-Rのハッシュリスト', 'Atualização {1}: listas de hashes do CTGP-R', 'Aggiornamento {1}: elenchi di hash di CTGP-R'),
    'Update {1}: downloading...': ('Actualización {1}: descargando...', '更新 {1}: ダウンロード中...', 'Atualização {1}: a transferir...', 'Aggiornamento {1}: download in corso...'),
    "the server offered an update for {1}, which RiftWii doesn't install": ('el servidor ofreció una actualización para {1}, que RiftWii no instala', 'サーバーが{1}の更新を提示しましたが、RiftWiiはそれをインストールしません', 'o servidor ofereceu uma atualização para {1}, que o RiftWii não instala', 'il server ha offerto un aggiornamento per {1}, che RiftWii non installa'),
    'the server offered {1} {2}, which is not newer than what is installed': ('el servidor ofreció {1} {2}, que no es más reciente que lo instalado', 'サーバーが{1} {2}を提示しましたが、インストール済みのものより新しくありません', 'o servidor ofereceu {1} {2}, que não é mais recente do que o que está instalado', 'il server ha offerto {1} {2}, che non è più recente di quanto installato'),
    'the server offered {1} {2} again after it was installed': ('el servidor volvió a ofrecer {1} {2} después de instalarlo', 'サーバーがインストール後に{1} {2}を再び提示しました', 'o servidor voltou a oferecer {1} {2} depois de ter sido instalado', 'il server ha offerto di nuovo {1} {2} dopo che era stato installato'),
    '{1} updates were installed in a row, the most at one start; the rest install next time': ('se instalaron {1} actualizaciones seguidas, el máximo en un inicio; el resto se instala la próxima vez', '{1}件の更新を続けてインストールしました。1回の起動ではこれが上限で、残りは次回インストールされます', 'foram instaladas {1} atualizações seguidas, o máximo num arranque; as restantes instalam-se da próxima vez', 'sono stati installati {1} aggiornamenti di fila, il massimo per un avvio; gli altri si installano la prossima volta'),
    'the last update went in, but its file on the SD card could not be moved aside': ('la última actualización se instaló, pero su archivo en la tarjeta SD no se pudo apartar', '最後の更新はインストールされましたが、SDカード上のそのファイルを移動できませんでした', 'a última atualização foi instalada, mas o seu ficheiro no cartão SD não pôde ser posto de lado', "l'ultimo aggiornamento è stato installato, ma il suo file sulla scheda SD non è stato possibile spostarlo"),
    "The next CTGP-R update needs more room in jelly.bin, so CTGP-R's channel installs it itself. CTGP-R starts now.": ('La siguiente actualización de CTGP-R necesita más espacio en jelly.bin, así que el canal de CTGP-R la instala por sí mismo. CTGP-R se inicia ahora.', '次のCTGP-Rの更新はjelly.binにもっと空きが必要なため、CTGP-Rのチャンネルが自分でインストールします。CTGP-Rを起動します。', 'A próxima atualização do CTGP-R precisa de mais espaço no jelly.bin, por isso o canal do CTGP-R instala-a ele próprio. O CTGP-R inicia agora.', 'Il prossimo aggiornamento di CTGP-R richiede più spazio in jelly.bin, quindi lo installa il canale di CTGP-R. CTGP-R si avvia ora.'),
    "The next CTGP-R update is in a form RiftWii can't install, so CTGP-R's channel installs it itself. CTGP-R starts now.": ('La siguiente actualización de CTGP-R está en un formato que RiftWii no puede instalar, así que el canal de CTGP-R la instala por sí mismo. CTGP-R se inicia ahora.', '次のCTGP-Rの更新はRiftWiiがインストールできない形式のため、CTGP-Rのチャンネルが自分でインストールします。CTGP-Rを起動します。', 'A próxima atualização do CTGP-R está num formato que o RiftWii não consegue instalar, por isso o canal do CTGP-R instala-a ele próprio. O CTGP-R inicia agora.', 'Il prossimo aggiornamento di CTGP-R è in un formato che RiftWii non sa installare, quindi lo installa il canale di CTGP-R. CTGP-R si avvia ora.'),
    "CTGP-R's hash lists were updated. CTGP-R's channel installs the next update itself. CTGP-R starts now.": ('Se han actualizado las listas de hashes de CTGP-R. El canal de CTGP-R instala la siguiente actualización por sí mismo. CTGP-R se inicia ahora.', 'CTGP-Rのハッシュリストが更新されました。次の更新はCTGP-Rのチャンネルが自分でインストールします。CTGP-Rを起動します。', 'As listas de hashes do CTGP-R foram atualizadas. O canal do CTGP-R instala a próxima atualização ele próprio. O CTGP-R inicia agora.', 'Gli elenchi di hash di CTGP-R sono stati aggiornati. Il prossimo aggiornamento lo installa il canale di CTGP-R. CTGP-R si avvia ora.'),
    "CTGP-R was updated to {1}. CTGP-R's channel installs the next update itself. CTGP-R starts now.": ('CTGP-R se ha actualizado a {1}. El canal de CTGP-R instala la siguiente actualización por sí mismo. CTGP-R se inicia ahora.', 'CTGP-Rは{1}に更新されました。次の更新はCTGP-Rのチャンネルが自分でインストールします。CTGP-Rを起動します。', 'O CTGP-R foi atualizado para {1}. O canal do CTGP-R instala a próxima atualização ele próprio. O CTGP-R inicia agora.', 'CTGP-R è stato aggiornato a {1}. Il prossimo aggiornamento lo installa il canale di CTGP-R. CTGP-R si avvia ora.'),
    'The CTGP-R update the server offers changed after Update was chosen, so nothing was downloaded. RiftWii checks again the next time CTGP-R starts. CTGP-R starts now.': ('La actualización de CTGP-R que ofrece el servidor cambió después de elegir Actualizar, así que no se descargó nada. RiftWii volverá a comprobarlo la próxima vez que se inicie CTGP-R. CTGP-R se inicia ahora.', '「更新」を選んだ後でサーバーが提示するCTGP-Rの更新が変わったため、何もダウンロードされませんでした。次にCTGP-Rを起動するときにRiftWiiが再確認します。CTGP-Rを起動します。', 'A atualização do CTGP-R oferecida pelo servidor mudou depois de escolher Atualizar, por isso nada foi transferido. O RiftWii volta a verificar da próxima vez que o CTGP-R iniciar. O CTGP-R inicia agora.', "L'aggiornamento di CTGP-R offerto dal server è cambiato dopo aver scelto Aggiorna, quindi non è stato scaricato nulla. RiftWii controllerà di nuovo al prossimo avvio di CTGP-R. CTGP-R si avvia ora."),
    'the update the server offers changed after Update was chosen, so nothing was downloaded': ('la actualización que ofrece el servidor cambió después de elegir Actualizar, así que no se descargó nada', '「更新」を選んだ後でサーバーが提示する更新が変わったため、何もダウンロードされませんでした', 'a atualização oferecida pelo servidor mudou depois de escolher Atualizar, por isso nada foi transferido', "l'aggiornamento offerto dal server è cambiato dopo aver scelto Aggiorna, quindi non è stato scaricato nulla"),
})
KO.update({
    'A CTGP-R update is available. Update CTGP-R to the latest version now? The first update is {1} MB; there may be more after it.':
        'CTGP-R 업데이트가 있습니다. 지금 CTGP-R을 최신 버전으로 업데이트할까요? 첫 업데이트는 {1} MB이며, 그 뒤에 더 있을 수 있습니다.',
    'A CTGP-R update is ready. Update CTGP-R to the latest version now?':
        'CTGP-R 업데이트가 준비되었습니다. 지금 CTGP-R을 최신 버전으로 업데이트할까요?',
    'CTGP-R was updated to {1}, but the next update could not be installed: {2}. CTGP-R starts now.':
        'CTGP-R이 {1}(으)로 업데이트되었지만 다음 업데이트를 설치할 수 없었습니다: {2}. CTGP-R을 시작합니다.',
    'CTGP-R was updated to {1}. CTGP-R starts now.':
        'CTGP-R이 {1}(으)로 업데이트되었습니다. CTGP-R을 시작합니다.',
    "CTGP-R's hash lists were updated, but the next update could not be installed: {1}. CTGP-R starts now.":
        'CTGP-R의 해시 목록이 업데이트되었지만 다음 업데이트를 설치할 수 없었습니다: {1}. CTGP-R을 시작합니다.',
    "CTGP-R's hash lists were updated. CTGP-R starts now.":
        'CTGP-R의 해시 목록이 업데이트되었습니다. CTGP-R을 시작합니다.',
    'File {1} of {2}':
        '파일 {1}/{2}',
    'Update {1}: CTGP-R {2} to {3}':
        '업데이트 {1}: CTGP-R {2}에서 {3}(으)로',
    "Update {1}: CTGP-R's hash lists":
        '업데이트 {1}: CTGP-R 해시 목록',
    'Update {1}: downloading...':
        '업데이트 {1}: 다운로드 중...',
    "the server offered an update for {1}, which RiftWii doesn't install":
        '서버가 {1}의 업데이트를 제공했지만 RiftWii는 이를 설치하지 않습니다',
    'The CTGP-R update the server offers changed after Update was chosen, so nothing was downloaded. RiftWii checks again the next time CTGP-R starts. CTGP-R starts now.':
        '업데이트를 선택한 뒤 서버가 제공하는 CTGP-R 업데이트가 바뀌어 아무것도 다운로드하지 않았습니다. 다음에 CTGP-R을 시작할 때 RiftWii가 다시 확인합니다. CTGP-R을 시작합니다.',
    'the update the server offers changed after Update was chosen, so nothing was downloaded':
        '업데이트를 선택한 뒤 서버가 제공하는 업데이트가 바뀌어 아무것도 다운로드하지 않았습니다',
    "The next CTGP-R update needs more room in jelly.bin, so CTGP-R's channel installs it itself. CTGP-R starts now.":
        '다음 CTGP-R 업데이트는 jelly.bin에 공간이 더 필요하므로 CTGP-R 채널이 직접 설치합니다. CTGP-R을 시작합니다.',
    "The next CTGP-R update is in a form RiftWii can't install, so CTGP-R's channel installs it itself. CTGP-R starts now.":
        '다음 CTGP-R 업데이트는 RiftWii가 설치할 수 없는 형식이므로 CTGP-R 채널이 직접 설치합니다. CTGP-R을 시작합니다.',
    "CTGP-R's hash lists were updated. CTGP-R's channel installs the next update itself. CTGP-R starts now.":
        'CTGP-R의 해시 목록이 업데이트되었습니다. 다음 업데이트는 CTGP-R 채널이 직접 설치합니다. CTGP-R을 시작합니다.',
    "CTGP-R was updated to {1}. CTGP-R's channel installs the next update itself. CTGP-R starts now.":
        'CTGP-R이 {1}(으)로 업데이트되었습니다. 다음 업데이트는 CTGP-R 채널이 직접 설치합니다. CTGP-R을 시작합니다.',
    'the server offered {1} {2}, which is not newer than what is installed':
        '서버가 {1} {2}을(를) 제공했지만 설치된 것보다 새롭지 않습니다',
    'the server offered {1} {2} again after it was installed':
        '서버가 설치 후에 {1} {2}을(를) 다시 제공했습니다',
    '{1} updates were installed in a row, the most at one start; the rest install next time':
        '{1}개의 업데이트를 연속으로 설치했습니다. 한 번 시작할 때의 최대치이며, 나머지는 다음에 설치됩니다',
    'the last update went in, but its file on the SD card could not be moved aside':
        '마지막 업데이트는 설치되었지만 SD 카드의 해당 파일을 옮길 수 없었습니다',
})
FR.update({
    'A CTGP-R update is available. Update CTGP-R to the latest version now? The first update is {1} MB; there may be more after it.':
        "Une mise à jour de CTGP-R est disponible. Mettre CTGP-R à jour vers la dernière version maintenant ? La première mise à jour fait {1} Mo ; il peut y en avoir d'autres après.",
    'A CTGP-R update is ready. Update CTGP-R to the latest version now?':
        'Une mise à jour de CTGP-R est prête. Mettre CTGP-R à jour vers la dernière version maintenant ?',
    'CTGP-R was updated to {1}, but the next update could not be installed: {2}. CTGP-R starts now.':
        "CTGP-R a été mis à jour vers {1}, mais la mise à jour suivante n'a pas pu être installée : {2}. CTGP-R démarre.",
    'CTGP-R was updated to {1}. CTGP-R starts now.':
        'CTGP-R a été mis à jour vers {1}. CTGP-R démarre.',
    "CTGP-R's hash lists were updated, but the next update could not be installed: {1}. CTGP-R starts now.":
        "Les listes de hachages de CTGP-R ont été mises à jour, mais la mise à jour suivante n'a pas pu être installée : {1}. CTGP-R démarre.",
    "CTGP-R's hash lists were updated. CTGP-R starts now.":
        'Les listes de hachages de CTGP-R ont été mises à jour. CTGP-R démarre.',
    'File {1} of {2}':
        'Fichier {1} sur {2}',
    'Update {1}: CTGP-R {2} to {3}':
        'Mise à jour {1} : CTGP-R {2} vers {3}',
    "Update {1}: CTGP-R's hash lists":
        'Mise à jour {1} : listes de hachages de CTGP-R',
    'Update {1}: downloading...':
        'Mise à jour {1} : téléchargement...',
    "the server offered an update for {1}, which RiftWii doesn't install":
        "le serveur a proposé une mise à jour pour {1}, que RiftWii n'installe pas",
    'The CTGP-R update the server offers changed after Update was chosen, so nothing was downloaded. RiftWii checks again the next time CTGP-R starts. CTGP-R starts now.':
        "La mise à jour de CTGP-R proposée par le serveur a changé après le choix de Mettre à jour, donc rien n'a été téléchargé. RiftWii vérifiera à nouveau au prochain démarrage de CTGP-R. CTGP-R démarre.",
    'the update the server offers changed after Update was chosen, so nothing was downloaded':
        "la mise à jour proposée par le serveur a changé après le choix de Mettre à jour, donc rien n'a été téléchargé",
    "The next CTGP-R update needs more room in jelly.bin, so CTGP-R's channel installs it itself. CTGP-R starts now.":
        "La prochaine mise à jour de CTGP-R a besoin de plus de place dans jelly.bin, donc la chaîne de CTGP-R l'installe elle-même. CTGP-R démarre.",
    "The next CTGP-R update is in a form RiftWii can't install, so CTGP-R's channel installs it itself. CTGP-R starts now.":
        "La prochaine mise à jour de CTGP-R est dans un format que RiftWii ne sait pas installer, donc la chaîne de CTGP-R l'installe elle-même. CTGP-R démarre.",
    "CTGP-R's hash lists were updated. CTGP-R's channel installs the next update itself. CTGP-R starts now.":
        'Les listes de hachages de CTGP-R ont été mises à jour. La chaîne de CTGP-R installe elle-même la mise à jour suivante. CTGP-R démarre.',
    "CTGP-R was updated to {1}. CTGP-R's channel installs the next update itself. CTGP-R starts now.":
        'CTGP-R a été mis à jour vers {1}. La chaîne de CTGP-R installe elle-même la mise à jour suivante. CTGP-R démarre.',
    'the server offered {1} {2}, which is not newer than what is installed':
        "le serveur a proposé {1} {2}, qui n'est pas plus récent que ce qui est installé",
    'the server offered {1} {2} again after it was installed':
        'le serveur a proposé à nouveau {1} {2} après son installation',
    '{1} updates were installed in a row, the most at one start; the rest install next time':
        "{1} mises à jour ont été installées à la suite, le maximum en un démarrage ; les autres s'installent la prochaine fois",
    'the last update went in, but its file on the SD card could not be moved aside':
        "la dernière mise à jour a été installée, mais son fichier sur la carte SD n'a pas pu être mis de côté",
})
T["CTGP-R's game image could not be prepared. The reason is in sd:/riftwii/boot.log."] = (
    "No se pudo preparar la imagen de juego de CTGP-R. El motivo está en sd:/riftwii/boot.log.",
    "CTGP-Rのゲームイメージを準備できませんでした。理由はsd:/riftwii/boot.logにあります。",
    "Não foi possível preparar a imagem de jogo do CTGP-R. O motivo está em sd:/riftwii/boot.log.",
    "Impossibile preparare l'immagine di gioco di CTGP-R. Il motivo è in sd:/riftwii/boot.log.",
)
KO["CTGP-R's game image could not be prepared. The reason is in sd:/riftwii/boot.log."] = "CTGP-R 게임 이미지를 준비하지 못했습니다. 이유는 sd:/riftwii/boot.log에 있습니다."
FR["CTGP-R's game image could not be prepared. The reason is in sd:/riftwii/boot.log."] = "Impossible de préparer l'image de jeu de CTGP-R. La raison se trouve dans sd:/riftwii/boot.log."
T["CTGP-R's channel needs a FAT32 partition on this USB drive, and RiftWii found none it can use. On a computer, shrink a partition on the drive and add a small FAT32 one (64 MB is enough); your games stay where they are."] = (
    'El canal de CTGP-R necesita una partición FAT32 en esta unidad USB, y RiftWii no encontró ninguna que pueda usar. En una computadora, reduce una partición de la unidad y añade una pequeña FAT32 (64 MB es suficiente); tus juegos se quedan donde están.',
    'CTGP-RのチャンネルにはこのUSBドライブにFAT32パーティションが必要ですが、RiftWiiは使えるものを見つけられませんでした。パソコンでドライブのパーティションを縮小して小さなFAT32を追加してください（64 MBで十分です）。ゲームはそのまま残ります。',
    'O canal do CTGP-R precisa de uma partição FAT32 nesta unidade USB, e o RiftWii não encontrou nenhuma que possa usar. No computador, reduza uma partição da unidade e adicione uma FAT32 pequena (64 MB é suficiente); seus jogos ficam onde estão.',
    "Il canale di CTGP-R ha bisogno di una partizione FAT32 su questa unità USB, e RiftWii non ne ha trovata nessuna utilizzabile. Su un computer, riduci una partizione dell'unità e aggiungi una piccola partizione FAT32 (64 MB bastano); i tuoi giochi restano dove sono.",
)
KO["CTGP-R's channel needs a FAT32 partition on this USB drive, and RiftWii found none it can use. On a computer, shrink a partition on the drive and add a small FAT32 one (64 MB is enough); your games stay where they are."] = 'CTGP-R 채널에는 이 USB 드라이브에 FAT32 파티션이 필요하지만, RiftWii가 사용할 수 있는 파티션을 찾지 못했습니다. 컴퓨터에서 드라이브의 파티션을 줄이고 작은 FAT32 파티션을 추가하세요(64 MB면 충분합니다). 게임은 그대로 유지됩니다.'
FR["CTGP-R's channel needs a FAT32 partition on this USB drive, and RiftWii found none it can use. On a computer, shrink a partition on the drive and add a small FAT32 one (64 MB is enough); your games stay where they are."] = "La chaîne de CTGP-R a besoin d'une partition FAT32 sur ce disque USB, et RiftWii n'en a trouvé aucune utilisable. Sur un ordinateur, réduis une partition du disque et ajoute une petite partition FAT32 (64 MB suffisent) ; tes jeux restent où ils sont."

T.update({
    "The SD card is full": (
        "La tarjeta SD está llena",
        "SDカードがいっぱいです",
        "O cartão SD está cheio",
        "La scheda SD è piena"),
    "The SD card can't be written": (
        "No se puede escribir en la tarjeta SD",
        "SDカードに書き込めません",
        "Não é possível escrever no cartão SD",
        "Non è possibile scrivere sulla scheda SD"),
    "RiftWii can't save new files, so settings, game choices, covers and logs may not be saved. Put the card in a computer, then move files to the computer or delete files you do not need to make room.": (
        "RiftWii no puede guardar archivos nuevos, por lo que los ajustes, las elecciones de juego, las carátulas y los registros podrían no guardarse. Pon la tarjeta en un ordenador y mueve archivos al ordenador o borra los archivos que no necesites para hacer sitio.",
        "RiftWiiが新しいファイルを保存できないため、設定やゲームの選択、ジャケット画像やログが保存されないことがあります。カードをパソコンに入れて、ファイルをパソコンに移動するか、不要なファイルを削除して空きを作ってください。",
        "O RiftWii não consegue guardar ficheiros novos, pelo que as opções, as escolhas de jogo, as capas e os registos podem não ser guardados. Ponha o cartão num computador e mova ficheiros para o computador ou apague ficheiros de que não precisa para libertar espaço.",
        "RiftWii non può salvare nuovi file, quindi impostazioni, scelte di gioco, copertine e registri potrebbero non essere salvati. Metti la scheda in un computer, poi sposta i file sul computer o elimina i file che non ti servono per fare spazio."),
    "RiftWii can't save new files, so settings, game choices, covers and logs may not be saved. The card may be locked or read-only. Put the card in a computer and check its lock switch.": (
        "RiftWii no puede guardar archivos nuevos, por lo que los ajustes, las elecciones de juego, las carátulas y los registros podrían no guardarse. La tarjeta puede estar bloqueada o en solo lectura. Pon la tarjeta en un ordenador y comprueba su interruptor de bloqueo.",
        "RiftWiiが新しいファイルを保存できないため、設定やゲームの選択、ジャケット画像やログが保存されないことがあります。カードがロックされているか、読み取り専用かもしれません。カードをパソコンで確認して、ロックスイッチを確認してください。",
        "O RiftWii não consegue guardar ficheiros novos, pelo que as opções, as escolhas de jogo, as capas e os registos podem não ser guardados. O cartão pode estar bloqueado ou em só leitura. Ponha o cartão num computador e verifique o interruptor de bloqueio.",
        "RiftWii non può salvare nuovi file, quindi impostazioni, scelte di gioco, copertine e registri potrebbero non essere salvati. La scheda potrebbe essere bloccata o in sola lettura. Metti la scheda in un computer e controlla l'interruttore di blocco."),
    "RiftWii can't save new files, so settings, game choices, covers and logs may not be saved. Put the card in a computer and check it for errors.": (
        "RiftWii no puede guardar archivos nuevos, por lo que los ajustes, las elecciones de juego, las carátulas y los registros podrían no guardarse. Pon la tarjeta en un ordenador y comprueba si tiene errores.",
        "RiftWiiが新しいファイルを保存できないため、設定やゲームの選択、ジャケット画像やログが保存されないことがあります。カードをパソコンに入れて、エラーがないかカードを確認してください。",
        "O RiftWii não consegue guardar ficheiros novos, pelo que as opções, as escolhas de jogo, as capas e os registos podem não ser guardados. Ponha o cartão num computador e verifique se tem erros.",
        "RiftWii non può salvare nuovi file, quindi impostazioni, scelte di gioco, copertine e registri potrebbero non essere salvati. Metti la scheda in un computer e controllala per errori."),
})
KO.update({
    "The SD card is full": "SD 카드가 가득 찼습니다",
    "The SD card can't be written": "SD 카드에 쓸 수 없습니다",
    "RiftWii can't save new files, so settings, game choices, covers and logs may not be saved. Put the card in a computer, then move files to the computer or delete files you do not need to make room.": "RiftWii가 새 파일을 저장할 수 없어 설정, 게임 선택, 커버 및 로그가 저장되지 않을 수 있습니다. 카드를 컴퓨터에 넣은 뒤 파일을 컴퓨터로 옮기거나 필요 없는 파일을 삭제해 공간을 만드세요.",
    "RiftWii can't save new files, so settings, game choices, covers and logs may not be saved. The card may be locked or read-only. Put the card in a computer and check its lock switch.": "RiftWii가 새 파일을 저장할 수 없어 설정, 게임 선택, 커버 및 로그가 저장되지 않을 수 있습니다. 카드가 잠겨 있거나 읽기 전용일 수 있습니다. 카드를 컴퓨터에 넣고 잠금 스위치를 확인하세요.",
    "RiftWii can't save new files, so settings, game choices, covers and logs may not be saved. Put the card in a computer and check it for errors.": "RiftWii가 새 파일을 저장할 수 없어 설정, 게임 선택, 커버 및 로그가 저장되지 않을 수 있습니다. 카드를 컴퓨터에 넣고 카드에 오류가 있는지 확인하세요.",
})
FR.update({
    "The SD card is full": "La carte SD est pleine",
    "The SD card can't be written": "La carte SD ne peut pas être écrite",
    "RiftWii can't save new files, so settings, game choices, covers and logs may not be saved. Put the card in a computer, then move files to the computer or delete files you do not need to make room.": "RiftWii ne peut pas enregistrer de nouveaux fichiers, donc les réglages, les choix de jeux, les pochettes et les journaux peuvent ne pas être enregistrés. Mettez la carte dans un ordinateur, puis déplacez des fichiers vers l'ordinateur ou supprimez les fichiers inutiles pour libérer de la place.",
    "RiftWii can't save new files, so settings, game choices, covers and logs may not be saved. The card may be locked or read-only. Put the card in a computer and check its lock switch.": "RiftWii ne peut pas enregistrer de nouveaux fichiers, donc les réglages, les choix de jeux, les pochettes et les journaux peuvent ne pas être enregistrés. La carte est peut-être verrouillée ou en lecture seule. Mettez la carte dans un ordinateur et vérifiez son commutateur de verrouillage.",
    "RiftWii can't save new files, so settings, game choices, covers and logs may not be saved. Put the card in a computer and check it for errors.": "RiftWii ne peut pas enregistrer de nouveaux fichiers, donc les réglages, les choix de jeux, les pochettes et les journaux peuvent ne pas être enregistrés. Mettez la carte dans un ordinateur et vérifiez si elle comporte des erreurs.",
})


# Emulated NAND manager.
T.update({
    'Manage emulated NAND': ('Gestionar NAND emulada', '仮想NANDの管理', 'Gerenciar NAND emulada', 'Gestisci NAND emulata'),
    "See and change what is in an emulated NAND: delete channels installed in it, copy a game's save or the Miis between it and the Wii, or remove its copy of the Wii settings.": (
        'Mira y cambia lo que hay en una NAND emulada: borra canales instalados en ella, copia la partida de un juego o los Mii entre ella y la Wii, o quita su copia de los ajustes de la Wii.',
        '仮想NANDの中身を見て変更します。インストールしたチャンネルの削除、ゲームのセーブやMiiのWiiとのコピー、Wiiの設定のコピーの削除ができます。',
        'Veja e mude o que há numa NAND emulada: apague canais instalados nela, copie o save de um jogo ou os Miis entre ela e o Wii, ou remova a cópia das configurações do Wii.',
        'Vedi e modifica il contenuto di una NAND emulata: elimina i canali installati, copia il salvataggio di un gioco o i Mii tra essa e la Wii, oppure rimuovi la sua copia delle impostazioni della Wii.'),
    'Copy save from Wii': ('Copiar partida desde Wii', 'Wiiからセーブをコピー', 'Copiar save do Wii', 'Copia salvataggio dalla Wii'),
    'Copy save to Wii': ('Copiar partida a Wii', 'Wiiへセーブをコピー', 'Copiar save para o Wii', 'Copia salvataggio sulla Wii'),
    'Delete emulated save': ('Borrar partida emulada', '仮想NANDのセーブを削除', 'Apagar save emulado', 'Elimina salvataggio emulato'),
    'Delete emulated title': ('Borrar título emulado', '仮想NANDのタイトルを削除', 'Apagar título emulado', 'Elimina titolo emulato'),
    'Copy to {1}': ('Copiar a {1}', '{1}へコピー', 'Copiar para {1}', 'Copia in {1}'),
    'Copies this game, its save and its ticket to {1}. RiftWii plays WiiWare and Virtual Console games from an emulated NAND on the SD card.': ('Copia este juego, su partida y su ticket a {1}. RiftWii juega a WiiWare y Virtual Console desde una NAND emulada en la tarjeta SD.', 'このゲームとセーブ、チケットを{1}へコピーします。RiftWiiはWiiウェアとバーチャルコンソールをSDカードの仮想NANDから遊びます。', 'Copia este jogo, seu save e seu ticket para {1}. O RiftWii joga WiiWare e Virtual Console a partir de uma NAND emulada no cartão SD.', 'Copia questo gioco, il suo salvataggio e il suo ticket in {1}. RiftWii avvia WiiWare e Virtual Console da una NAND emulata sulla scheda SD.'),
    '{1}\nfrom {2}\nto {3}\nThe game, its save and its ticket are copied; the original stays. Keep the Wii turned on until copying finishes.': ('{1}\nde {2}\na {3}\nSe copian el juego, su partida y su ticket; el original se queda. No apagues la Wii hasta que termine.', '{1}\n{2}から\n{3}へ\nゲームとセーブ、チケットをコピーします。元のデータは残ります。終わるまでWiiの電源を切らないでください。', '{1}\nde {2}\npara {3}\nO jogo, o save e o ticket são copiados; o original fica. Não desligue o Wii até terminar.', "{1}\nda {2}\na {3}\nVengono copiati il gioco, il salvataggio e il ticket; l'originale resta. Non spegnere la Wii finché non ha finito."),
    'Copied to {1}. Home shows it after the drives are read again.': ('Copiado a {1}. Inicio lo muestra cuando se vuelvan a leer las unidades.', '{1}へコピーしました。ドライブをもう一度読み込むとホームに表示されます。', 'Copiado para {1}. O Início mostra depois que as unidades forem lidas de novo.', 'Copiato in {1}. La Home lo mostra quando le unità vengono rilette.'),
    'The title could not be copied. See session.log for details.': ('No se pudo copiar el título. Consulta session.log para ver los detalles.', 'タイトルをコピーできませんでした。詳しくはsession.logを見てください。', 'Não foi possível copiar o título. Veja os detalhes em session.log.', 'Impossibile copiare il titolo. Vedi session.log per i dettagli.'),
    'Checking the memory card in slot {1}...': ('Comprobando la tarjeta de memoria de la ranura {1}...', 'スロット{1}のメモリーカードを確認しています...', 'Verificando o cartão de memória no slot {1}...', 'Controllo della memory card nello slot {1}...'),
    "The memory card in slot {1} did not answer. Take it out, put it back in and restart RiftWii, or use this game's SD card for now.": ('La tarjeta de memoria de la ranura {1} no responde. Sácala, vuelve a insertarla y reinicia RiftWii, o usa por ahora la tarjeta SD de este juego.', 'スロット{1}のメモリーカードが応答しません。抜いて差し直してからRiftWiiを再起動するか、今はこのゲームのSDカードを使ってください。', 'O cartão de memória no slot {1} não respondeu. Retire-o, coloque-o de novo e reinicie o RiftWii, ou use por enquanto o cartão SD deste jogo.', "La memory card nello slot {1} non ha risposto. Toglila, reinseriscila e riavvia RiftWii, oppure per ora usa la scheda SD di questo gioco."),
    'This title is already in {1}. Delete it there first to copy it again.': ('Este título ya está en {1}. Bórralo allí primero para volver a copiarlo.', 'このタイトルはすでに{1}にあります。もう一度コピーするには、先にそちらを削除してください。', 'Este título já está em {1}. Apague-o lá primeiro para copiá-lo de novo.', 'Questo titolo è già in {1}. Eliminalo prima lì per copiarlo di nuovo.'),
    'Remove Wii settings': ('Quitar ajustes de Wii', 'Wii設定のコピーを削除', 'Remover configurações do Wii', 'Rimuovi impostazioni Wii'),
    'SYSCONF: {1}; setting.txt: {2}': ('SYSCONF: {1}; setting.txt: {2}', 'SYSCONF: {1}; setting.txt: {2}', 'SYSCONF: {1}; setting.txt: {2}', 'SYSCONF: {1}; setting.txt: {2}'),
    'Present': ('Presente', 'あり', 'Presente', 'Presente'),
    'Missing': ('Ausente', 'なし', 'Ausente', 'Assente'),
    'Wii memory': ('Memoria de Wii', 'Wii本体のメモリー', 'Memória do Wii', 'Memoria della Wii'),
    'Continue': ('Continuar', '続ける', 'Continuar', 'Continua'),
    'Write to Wii': ('Escribir en Wii', 'Wii本体に書き込む', 'Gravar no Wii', 'Scrivi sulla Wii'),
    'Working...': ('Procesando...', '処理中...', 'Processando...', 'Operazione in corso...'),
    'Done.': ('Hecho.', '完了しました。', 'Concluído.', 'Fatto.'),
    'The emulated NAND folder could not be read. See session.log for details.': ('No se pudo leer la carpeta de NAND emulada. Consulta session.log.', '仮想NANDのフォルダを読み込めません。詳細はsession.logを確認してください。', 'Não foi possível ler a pasta da NAND emulada. Veja session.log.', 'Impossibile leggere la cartella della NAND emulata. Vedi session.log.'),
    'The destination will be replaced. A backup is kept in the emulated NAND folder first. Keep the Wii turned on until copying finishes.': ('Se reemplazará el destino. Primero se guardará una copia en la carpeta de NAND emulada. No apagues la Wii hasta terminar.', 'コピー先を置き換えます。先に仮想NANDのフォルダにバックアップを保存します。コピーが終わるまでWiiの電源を切らないでください。', 'O destino será substituído. Uma cópia será guardada antes na pasta da NAND emulada. Mantenha o Wii ligado até terminar.', 'La destinazione verrà sostituita. Prima verrà salvata una copia nella cartella della NAND emulata. Lascia la Wii accesa fino alla fine.'),
    "This replaces data in the Wii's own memory. Your current save or Miis will change. Are you sure you want to write to the Wii?": ('Esto reemplaza datos de la memoria de Wii. Cambiará tu partida o tus Miis. ¿Seguro que quieres escribir en la Wii?', 'Wii本体のメモリーのデータを置き換えます。現在のセーブやMiiが変わります。本当にWii本体に書き込みますか？', 'Isto substitui dados da memória do Wii. Seu save ou Miis atuais serão alterados. Quer mesmo gravar no Wii?', 'Verranno sostituiti dati nella memoria della Wii. Il salvataggio o i Mii attuali cambieranno. Vuoi davvero scrivere sulla Wii?'),
    'The selected emulated title or save will be deleted. Deleting a title also deletes its save and ticket. This cannot be undone.': ('Se borrará el título o la partida emulada. Borrar un título también borra su partida y ticket. No se puede deshacer.', '選んだ仮想NANDのタイトルやセーブを削除します。タイトルの削除ではセーブとチケットも削除します。元に戻せません。', 'O título ou save emulado será apagado. Apagar um título também apaga seu save e ticket. Isso não pode ser desfeito.', 'Il titolo o salvataggio emulato verrà eliminato. Eliminare un titolo elimina anche salvataggio e ticket. Non puoi annullare.'),
    'The action could not finish. A save may have been partly copied. Backups stay in the emulated NAND folder. See session.log for details.': ('No se pudo terminar. Una partida puede haberse copiado parcialmente. Las copias siguen en la carpeta de NAND emulada. Consulta session.log.', '処理を完了できませんでした。セーブの一部だけがコピーされた可能性があります。バックアップは仮想NANDのフォルダにあります。詳細はsession.logを確認してください。', 'A ação não terminou. Um save pode ter sido copiado em parte. As cópias ficam na pasta da NAND emulada. Veja session.log.', 'Operazione non completata. Un salvataggio potrebbe essere stato copiato solo in parte. Le copie restano nella cartella della NAND emulata. Vedi session.log.'),
    "The emulated Wii settings will be backed up and removed. The Wii's own settings stay as they are.": ('Se guardará una copia de los ajustes de Wii emulados y se quitarán. Los ajustes de la Wii no cambiarán.', '仮想NANDのWii設定をバックアップして削除します。Wii本体の設定は変わりません。', 'As configurações emuladas do Wii serão copiadas e removidas. As configurações do próprio Wii ficam como estão.', 'Le impostazioni Wii emulate verranno copiate e rimosse. Le impostazioni della Wii resteranno invariate.'),
})
KO.update({
    'Manage emulated NAND': '에뮬레이트 NAND 관리',
    "See and change what is in an emulated NAND: delete channels installed in it, copy a game's save or the Miis between it and the Wii, or remove its copy of the Wii settings.": '에뮬레이트 NAND의 내용을 보고 바꿉니다. 설치한 채널을 삭제하거나, 게임 세이브 데이터나 Mii를 Wii와 서로 복사하거나, Wii 설정 사본을 지울 수 있습니다.',
    'Copy save from Wii': 'Wii에서 저장 데이터 복사',
    'Copy save to Wii': 'Wii로 저장 데이터 복사',
    'Delete emulated save': '에뮬레이트 저장 데이터 삭제',
    'Delete emulated title': '에뮬레이트 타이틀 삭제',
    'Copy to {1}': '{1}(으)로 복사',
    'Copies this game, its save and its ticket to {1}. RiftWii plays WiiWare and Virtual Console games from an emulated NAND on the SD card.': '이 게임과 저장 데이터, 티켓을 {1}(으)로 복사합니다. RiftWii는 SD 카드의 에뮬레이트 NAND에서 WiiWare와 버추얼 콘솔을 실행합니다.',
    '{1}\nfrom {2}\nto {3}\nThe game, its save and its ticket are copied; the original stays. Keep the Wii turned on until copying finishes.': '{1}\n{2}에서\n{3}(으)로\n게임과 저장 데이터, 티켓을 복사합니다. 원본은 그대로 남습니다. 끝날 때까지 Wii를 끄지 마세요.',
    'Copied to {1}. Home shows it after the drives are read again.': '{1}(으)로 복사했습니다. 드라이브를 다시 읽으면 홈에 표시됩니다.',
    'The title could not be copied. See session.log for details.': '타이틀을 복사할 수 없습니다. 자세한 내용은 session.log를 확인하세요.',
    'Checking the memory card in slot {1}...': '슬롯 {1}의 메모리 카드를 확인하는 중...',
    "The memory card in slot {1} did not answer. Take it out, put it back in and restart RiftWii, or use this game's SD card for now.": '슬롯 {1}의 메모리 카드가 응답하지 않습니다. 뺐다가 다시 꽂고 RiftWii를 다시 시작하거나, 지금은 이 게임의 SD 카드를 사용하세요.',
    'This title is already in {1}. Delete it there first to copy it again.': '이 타이틀은 이미 {1}에 있습니다. 다시 복사하려면 먼저 그곳에서 삭제하세요.',
    'Remove Wii settings': 'Wii 설정 사본 삭제',
    'SYSCONF: {1}; setting.txt: {2}': 'SYSCONF: {1}; setting.txt: {2}',
    'Present': '있음',
    'Missing': '없음',
    'Wii memory': 'Wii 본체 메모리',
    'Continue': '계속',
    'Write to Wii': 'Wii에 쓰기',
    'Working...': '처리 중...',
    'Done.': '완료했습니다.',
    'The emulated NAND folder could not be read. See session.log for details.': '에뮬레이트 NAND 폴더를 읽을 수 없습니다. 자세한 내용은 session.log를 확인하세요.',
    'The destination will be replaced. A backup is kept in the emulated NAND folder first. Keep the Wii turned on until copying finishes.': '대상을 교체합니다. 먼저 에뮬레이트 NAND 폴더에 백업을 저장합니다. 복사가 끝날 때까지 Wii를 켜 두세요.',
    "This replaces data in the Wii's own memory. Your current save or Miis will change. Are you sure you want to write to the Wii?": 'Wii 본체 메모리의 데이터를 교체합니다. 현재 저장 데이터나 Mii가 바뀝니다. 정말 Wii에 쓰시겠습니까?',
    'The selected emulated title or save will be deleted. Deleting a title also deletes its save and ticket. This cannot be undone.': '선택한 에뮬레이트 타이틀이나 저장 데이터를 삭제합니다. 타이틀을 삭제하면 저장 데이터와 티켓도 삭제됩니다. 되돌릴 수 없습니다.',
    'The action could not finish. A save may have been partly copied. Backups stay in the emulated NAND folder. See session.log for details.': '작업을 마치지 못했습니다. 저장 데이터가 일부만 복사되었을 수 있습니다. 백업은 에뮬레이트 NAND 폴더에 있습니다. session.log를 확인하세요.',
    "The emulated Wii settings will be backed up and removed. The Wii's own settings stay as they are.": '에뮬레이트 Wii 설정을 백업하고 삭제합니다. Wii 본체의 설정은 그대로 유지됩니다.',
})
FR.update({
    'Manage emulated NAND': 'Gérer la NAND émulée',
    "See and change what is in an emulated NAND: delete channels installed in it, copy a game's save or the Miis between it and the Wii, or remove its copy of the Wii settings.": "Voir et modifier le contenu d'une NAND émulée : supprimer les chaînes qui y sont installées, copier la sauvegarde d'un jeu ou les Mii entre elle et la Wii, ou retirer sa copie des paramètres de la Wii.",
    'Copy save from Wii': 'Copier la sauvegarde depuis la Wii',
    'Copy save to Wii': 'Copier la sauvegarde vers la Wii',
    'Delete emulated save': 'Supprimer la sauvegarde émulée',
    'Delete emulated title': 'Supprimer le titre émulé',
    'Copy to {1}': 'Copier dans {1}',
    'Copies this game, its save and its ticket to {1}. RiftWii plays WiiWare and Virtual Console games from an emulated NAND on the SD card.': 'Copie ce jeu, sa sauvegarde et son ticket dans {1}. RiftWii lance les jeux WiiWare et Console Virtuelle depuis une NAND émulée sur la carte SD.',
    '{1}\nfrom {2}\nto {3}\nThe game, its save and its ticket are copied; the original stays. Keep the Wii turned on until copying finishes.': "{1}\nde {2}\nvers {3}\nLe jeu, sa sauvegarde et son ticket sont copiés ; l'original reste. Laissez la Wii allumée jusqu'à la fin.",
    'Copied to {1}. Home shows it after the drives are read again.': "Copié dans {1}. L'accueil l'affiche une fois les supports relus.",
    'The title could not be copied. See session.log for details.': 'Impossible de copier le titre. Voir session.log pour les détails.',
    'Checking the memory card in slot {1}...': 'Vérification de la carte mémoire du port {1}...',
    "The memory card in slot {1} did not answer. Take it out, put it back in and restart RiftWii, or use this game's SD card for now.": "La carte mémoire du port {1} ne répond pas. Retirez-la, remettez-la et redémarrez RiftWii, ou utilisez pour l'instant la carte SD de ce jeu.",
    'This title is already in {1}. Delete it there first to copy it again.': "Ce titre est déjà dans {1}. Supprimez-le d'abord là-bas pour le copier à nouveau.",
    'Remove Wii settings': 'Retirer les paramètres Wii',
    'SYSCONF: {1}; setting.txt: {2}': 'SYSCONF : {1} ; setting.txt : {2}',
    'Present': 'Présent',
    'Missing': 'Absent',
    'Wii memory': 'Mémoire de la Wii',
    'Continue': 'Continuer',
    'Write to Wii': 'Écrire sur la Wii',
    'Working...': 'Opération en cours...',
    'Done.': 'Terminé.',
    'The emulated NAND folder could not be read. See session.log for details.': 'Le dossier de NAND émulée est illisible. Consultez session.log.',
    'The destination will be replaced. A backup is kept in the emulated NAND folder first. Keep the Wii turned on until copying finishes.': 'La destination sera remplacée. Une copie sera conservée dans le dossier de NAND émulée. Laissez la Wii allumée pendant la copie.',
    "This replaces data in the Wii's own memory. Your current save or Miis will change. Are you sure you want to write to the Wii?": 'Les données dans la mémoire de la Wii seront remplacées. Votre sauvegarde ou vos Mii vont changer. Voulez-vous vraiment écrire sur la Wii ?',
    'The selected emulated title or save will be deleted. Deleting a title also deletes its save and ticket. This cannot be undone.': 'Le titre ou la sauvegarde émulée sera supprimé. Supprimer un titre supprime aussi sa sauvegarde et son ticket. Cette action est définitive.',
    'The action could not finish. A save may have been partly copied. Backups stay in the emulated NAND folder. See session.log for details.': 'L’action a échoué. Une sauvegarde peut avoir été partiellement copiée. Les copies restent dans le dossier de NAND émulée. Consultez session.log.',
    "The emulated Wii settings will be backed up and removed. The Wii's own settings stay as they are.": 'Les paramètres Wii émulés seront sauvegardés puis retirés. Les paramètres de la Wii resteront inchangés.',
})

# SteamGridDB keys are entered locally and only their last four characters
# are shown after saving. Keep the labels short for the Online settings.
T.update({
    "SteamGridDB key": ("Clave de SteamGridDB", "SteamGridDB キー", "Chave do SteamGridDB", "Chiave SteamGridDB"),
    "Clear SteamGridDB key": ("Borrar clave de SteamGridDB", "SteamGridDB キーを消去", "Apagar chave do SteamGridDB", "Cancella chiave SteamGridDB"),
    "Ends in {1}": ("Termina en {1}", "最後の4文字: {1}", "Termina em {1}", "Termina con {1}"),
    "Use 16 to 128 letters, numbers, - or _.": (
        "Usa de 16 a 128 letras, números, - o _.",
        "16〜128文字の英数字、-、_を使ってください。",
        "Use de 16 a 128 letras, números, - ou _.",
        "Usa da 16 a 128 lettere, numeri, - o _."),
    "SteamGridDB key saved.": ("Clave de SteamGridDB guardada.", "SteamGridDBのキーを保存しました。", "Chave do SteamGridDB salva.", "Chiave SteamGridDB salvata."),
    "SteamGridDB key cleared.": ("Clave de SteamGridDB borrada.", "SteamGridDBのキーを消去しました。", "Chave do SteamGridDB apagada.", "Chiave SteamGridDB cancellata."),
    "Could not change the SteamGridDB key. Check the SD card.": (
        "No se pudo cambiar la clave de SteamGridDB. Revisa la tarjeta SD.",
        "SteamGridDBのキーを変更できませんでした。SDカードを確認してください。",
        "Não foi possível alterar a chave do SteamGridDB. Verifique o cartão SD.",
        "Impossibile cambiare la chiave SteamGridDB. Controlla la scheda SD."),
})
KO.update({
    "SteamGridDB key": "SteamGridDB 키",
    "Clear SteamGridDB key": "SteamGridDB 키 지우기",
    "Ends in {1}": "마지막 4글자: {1}",
    "Use 16 to 128 letters, numbers, - or _.": "영문자, 숫자, - 또는 _로 16~128글자를 입력하세요.",
    "SteamGridDB key saved.": "SteamGridDB 키를 저장했습니다.",
    "SteamGridDB key cleared.": "SteamGridDB 키를 지웠습니다.",
    "Could not change the SteamGridDB key. Check the SD card.": "SteamGridDB 키를 바꿀 수 없습니다. SD 카드를 확인하세요.",
})
FR.update({
    "SteamGridDB key": "Clé SteamGridDB",
    "Clear SteamGridDB key": "Effacer la clé SteamGridDB",
    "Ends in {1}": "Se termine par {1}",
    "Use 16 to 128 letters, numbers, - or _.": "Utilisez de 16 à 128 lettres, chiffres, - ou _.",
    "SteamGridDB key saved.": "Clé SteamGridDB enregistrée.",
    "SteamGridDB key cleared.": "Clé SteamGridDB effacée.",
    "Could not change the SteamGridDB key. Check the SD card.": "Impossible de modifier la clé SteamGridDB. Vérifiez la carte SD.",
})


# Importing a Nintendont controller layout.
T.update({
    'Import from Nintendont': (
        'Importar de Nintendont',
        'Nintendontからコピー',
        'Importar do Nintendont',
        'Importa da Nintendont',
    ),
    'There is not enough free memory.': (
        'No hay suficiente memoria libre.',
        '空きメモリーが足りません。',
        'Não há memória livre suficiente.',
        'Memoria libera insufficiente.',
    ),
    'No controller files were found. Check controller.ini in the root or nintendont folder, or VID_PID.ini in controllers, on the SD card or USB drive.': (
        'No se encontraron archivos de mando. Busca controller.ini en la raíz o en nintendont, o VID_PID.ini en controllers, en la SD o la unidad USB.',
        'コントローラーのファイルがありません。SDカードかUSBドライブのルートかnintendontフォルダのcontroller.ini、またはcontrollersのVID_PID.iniを確認してください。',
        'Nenhum arquivo de controle encontrado. Confira controller.ini na raiz ou em nintendont, ou VID_PID.ini em controllers, no SD ou na unidade USB.',
        "Nessun file del controller trovato. Controlla controller.ini nella radice o in nintendont, oppure VID_PID.ini in controllers, sulla SD o sull'unità USB.",
    ),
    'Only the first 64 files and 512 entries per folder are checked. Move the files you want into a smaller controllers folder, then try again.': (
        'Solo se comprueban los primeros 64 archivos y 512 entradas por carpeta. Pon los archivos que quieras en una carpeta controllers más pequeña y vuelve a intentarlo.',
        '最初の64ファイルと各フォルダの512項目まで確認します。使いたいファイルを、項目の少ないcontrollersフォルダに入れて、もう一度お試しください。',
        'Só os primeiros 64 arquivos e 512 itens por pasta são verificados. Ponha os arquivos desejados numa pasta controllers menor e tente de novo.',
        'Vengono controllati solo i primi 64 file e 512 elementi per cartella. Metti i file desiderati in una cartella controllers più piccola e riprova.',
    ),
    'Import': (
        'Importar',
        'コピー',
        'Importar',
        'Importa',
    ),
    'Press A to check and copy this layout to sd:/riftwii/controllers. Existing files ask before being replaced. Restart RiftWii to use imported layouts.': (
        'Pulsa A para comprobar y copiar esta configuración a sd:/riftwii/controllers. Se pregunta antes de reemplazar archivos. Reinicia RiftWii para usarla.',
        'Aでこの設定を確認してsd:/riftwii/controllersにコピーします。同じファイルがあるときは確認します。使うにはRiftWiiを再起動してください。',
        'Aperte A para verificar e copiar esta configuração para sd:/riftwii/controllers. Arquivos existentes pedem confirmação antes da troca. Reinicie o RiftWii para usá-la.',
        'Premi A per controllare e copiare questa configurazione in sd:/riftwii/controllers. I file esistenti chiedono conferma prima di essere sostituiti. Riavvia RiftWii per usarla.',
    ),
    'The file could not be read.': (
        'No se pudo leer el archivo.',
        'ファイルを読み込めませんでした。',
        'Não foi possível ler o arquivo.',
        'Impossibile leggere il file.',
    ),
    'The controller file is larger than 8 KiB.': (
        'El archivo del mando supera los 8 KiB.',
        'コントローラーのファイルが8 KiBを超えています。',
        'O arquivo do controle tem mais de 8 KiB.',
        'Il file del controller supera 8 KiB.',
    ),
    'This layout is invalid or unsupported. See session.log for details.': (
        'Esta configuración no es válida o no es compatible. Más detalles en session.log.',
        'この設定は無効か未対応です。詳しくはsession.logを確認してください。',
        'Esta configuração é inválida ou não é compatível. Veja os detalhes em session.log.',
        'Questa configurazione non è valida o non è supportata. Dettagli in session.log.',
    ),
    'The device IDs in the file do not match its filename.': (
        'Los identificadores del dispositivo no coinciden con el nombre del archivo.',
        'ファイル内の機器IDがファイル名と一致しません。',
        'Os IDs do dispositivo no arquivo não correspondem ao nome do arquivo.',
        'Gli ID del dispositivo nel file non corrispondono al suo nome.',
    ),
    'Skipped': (
        'Omitido',
        'スキップ',
        'Ignorado',
        'Saltato',
    ),
    "The layout could not be saved. Check the SD card's free space and lock switch.": (
        'No se pudo guardar la configuración. Comprueba el espacio libre y el bloqueo de la SD.',
        '設定を保存できませんでした。SDカードの空き容量とロックスイッチを確認してください。',
        'Não foi possível salvar a configuração. Confira o espaço livre e a trava do cartão SD.',
        'Impossibile salvare la configurazione. Controlla lo spazio libero e il blocco della SD.',
    ),
    '{1} already exists. Replace it with {2}?': (
        '{1} ya existe. ¿Reemplazarlo por {2}?',
        '{1}はすでにあります。{2}で置き換えますか？',
        '{1} já existe. Substituir por {2}?',
        '{1} esiste già. Sostituirlo con {2}?',
    ),
    'The existing layout was kept.': (
        'Se ha conservado la configuración existente.',
        '今の設定を残しました。',
        'A configuração existente foi mantida.',
        'La configurazione esistente è stata conservata.',
    ),
    'Imported': (
        'Importado',
        'コピー済み',
        'Importado',
        'Importato',
    ),
    'Copied {1} to {2}. Restart RiftWii to use it.': (
        'Se copió {1} a {2}. Reinicia RiftWii para usarlo.',
        '{1}を{2}にコピーしました。使うにはRiftWiiを再起動してください。',
        '{1} foi copiado para {2}. Reinicie o RiftWii para usá-lo.',
        '{1} copiato in {2}. Riavvia RiftWii per usarlo.',
    ),
})
KO.update({
    'Import from Nintendont': 'Nintendont에서 가져오기',
    'There is not enough free memory.': '여유 메모리가 부족합니다.',
    'No controller files were found. Check controller.ini in the root or nintendont folder, or VID_PID.ini in controllers, on the SD card or USB drive.': '컨트롤러 파일이 없습니다. SD 카드나 USB 드라이브의 루트 또는 nintendont 폴더에 있는 controller.ini, 또는 controllers의 VID_PID.ini를 확인하세요.',
    'Only the first 64 files and 512 entries per folder are checked. Move the files you want into a smaller controllers folder, then try again.': '처음 64개 파일과 폴더당 512개 항목만 확인합니다. 원하는 파일을 항목이 적은 controllers 폴더에 넣고 다시 시도하세요.',
    'Import': '가져오기',
    'Press A to check and copy this layout to sd:/riftwii/controllers. Existing files ask before being replaced. Restart RiftWii to use imported layouts.': 'A를 눌러 설정을 확인하고 sd:/riftwii/controllers로 복사합니다. 기존 파일은 교체 전에 확인합니다. 가져온 설정을 쓰려면 RiftWii를 다시 시작하세요.',
    'The file could not be read.': '파일을 읽지 못했습니다.',
    'The controller file is larger than 8 KiB.': '컨트롤러 파일이 8 KiB보다 큽니다.',
    'This layout is invalid or unsupported. See session.log for details.': '잘못되었거나 지원하지 않는 설정입니다. 자세한 내용은 session.log를 확인하세요.',
    'The device IDs in the file do not match its filename.': '파일 안의 기기 ID가 파일 이름과 다릅니다.',
    'Skipped': '건너뜀',
    "The layout could not be saved. Check the SD card's free space and lock switch.": '설정을 저장하지 못했습니다. SD 카드의 여유 공간과 잠금 스위치를 확인하세요.',
    '{1} already exists. Replace it with {2}?': '{1}이(가) 이미 있습니다. {2}(으)로 교체할까요?',
    'The existing layout was kept.': '기존 설정을 유지했습니다.',
    'Imported': '가져옴',
    'Copied {1} to {2}. Restart RiftWii to use it.': '{1}을(를) {2}(으)로 복사했습니다. 사용하려면 RiftWii를 다시 시작하세요.',
})
FR.update({
    'Import from Nintendont': 'Importer depuis Nintendont',
    'There is not enough free memory.': "Il n'y a pas assez de mémoire libre.",
    'No controller files were found. Check controller.ini in the root or nintendont folder, or VID_PID.ini in controllers, on the SD card or USB drive.': 'Aucun fichier de manette trouvé. Cherchez controller.ini à la racine ou dans nintendont, ou VID_PID.ini dans controllers, sur la SD ou le lecteur USB.',
    'Only the first 64 files and 512 entries per folder are checked. Move the files you want into a smaller controllers folder, then try again.': 'Seuls les 64 premiers fichiers et 512 éléments par dossier sont vérifiés. Placez les fichiers voulus dans un dossier controllers plus petit, puis réessayez.',
    'Import': 'Importer',
    'Press A to check and copy this layout to sd:/riftwii/controllers. Existing files ask before being replaced. Restart RiftWii to use imported layouts.': "Appuyez sur A pour vérifier et copier cette configuration dans sd:/riftwii/controllers. Tout remplacement demande confirmation. Redémarrez RiftWii pour l'utiliser.",
    'The file could not be read.': 'Impossible de lire le fichier.',
    'The controller file is larger than 8 KiB.': 'Le fichier de manette dépasse 8 KiB.',
    'This layout is invalid or unsupported. See session.log for details.': 'Cette configuration est invalide ou non prise en charge. Voir session.log pour les détails.',
    'The device IDs in the file do not match its filename.': "Les identifiants de l'appareil dans le fichier ne correspondent pas à son nom.",
    'Skipped': 'Ignoré',
    "The layout could not be saved. Check the SD card's free space and lock switch.": "Impossible d'enregistrer la configuration. Vérifiez l'espace libre et le verrou de la carte SD.",
    '{1} already exists. Replace it with {2}?': '{1} existe déjà. Le remplacer par {2} ?',
    'The existing layout was kept.': 'La configuration existante a été conservée.',
    'Imported': 'Importé',
    'Copied {1} to {2}. Restart RiftWii to use it.': "{1} a été copié vers {2}. Redémarrez RiftWii pour l'utiliser.",
})

# Settings grid help and grouped emulated NAND titles.
T.update({
    'Wii Menu or power off.': (
        'Menú de Wii o apagar.',
        'Wiiメニュー、または電源オフ。',
        'Menu do Wii ou desligar.',
        'Menu Wii o spegnimento.',
    ),
    'Homebrew Channel, Wii Menu, restart or power off.': (
        'Canal Homebrew, menú de Wii, reiniciar o apagar.',
        'ホームブリューチャンネル、Wiiメニュー、再起動、電源オフ。',
        'Homebrew Channel, Menu do Wii, reiniciar ou desligar.',
        'Canale Homebrew, Menu Wii, riavvio o spegnimento.',
    ),
    'Homebrew Channel, Wii Menu, Priiloader or power off.': (
        'Canal Homebrew, menú de Wii, Priiloader o apagar.',
        'ホームブリューチャンネル、Wiiメニュー、Priiloader、電源オフ。',
        'Homebrew Channel, Menu do Wii, Priiloader ou desligar.',
        'Canale Homebrew, Menu Wii, Priiloader o spegnimento.',
    ),
    'System titles cannot be deleted.': (
        'Los títulos del sistema no se pueden borrar.',
        'システムのタイトルは削除できません。',
        'Títulos do sistema não podem ser apagados.',
        'I titoli di sistema non possono essere eliminati.',
    ),
    'Reading titles...': (
        'Leyendo títulos...',
        'タイトルを読み込んでいます...',
        'Lendo títulos...',
        'Lettura dei titoli...',
    ),
    'Reading folders...': (
        'Leyendo carpetas...',
        'フォルダーを読み込んでいます...',
        'Lendo pastas...',
        'Lettura delle cartelle...',
    ),
    'Disc game saves': (
        'Partidas de juegos en disco',
        'ディスクのゲームのセーブ',
        'Saves de jogos em disco',
        'Salvataggi dei giochi su disco',
    ),
    'System channels': (
        'Canales del sistema',
        'システムチャンネル',
        'Canais do sistema',
        'Canali di sistema',
    ),
    'Hidden titles': (
        'Títulos ocultos',
        '非表示のタイトル',
        'Títulos ocultos',
        'Titoli nascosti',
    ),
    'Other titles': (
        'Otros títulos',
        'その他のタイトル',
        'Outros títulos',
        'Altri titoli',
    ),
    'Emulated + Wii': (
        'Emulada + Wii',
        '仮想NANDとWii',
        'Emulada + Wii',
        'Emulata + Wii',
    ),
})
KO.update({
    'Wii Menu or power off.': 'Wii 메뉴 또는 전원 끄기.',
    'Homebrew Channel, Wii Menu, restart or power off.': '홈브류 채널, Wii 메뉴, 다시 시작 또는 전원 끄기.',
    'Homebrew Channel, Wii Menu, Priiloader or power off.': '홈브류 채널, Wii 메뉴, Priiloader 또는 전원 끄기.',
    'System titles cannot be deleted.': '시스템 타이틀은 삭제할 수 없습니다.',
    'Reading titles...': '타이틀 읽는 중...',
    'Reading folders...': '폴더 읽는 중...',
    'Disc game saves': '디스크 게임 세이브',
    'System channels': '시스템 채널',
    'Hidden titles': '숨겨진 타이틀',
    'Other titles': '기타 타이틀',
    'Emulated + Wii': '에뮬레이트 + Wii',
})
FR.update({
    'Wii Menu or power off.': 'Menu Wii ou extinction.',
    'Homebrew Channel, Wii Menu, restart or power off.': 'Chaîne Homebrew, Menu Wii, redémarrage ou extinction.',
    'Homebrew Channel, Wii Menu, Priiloader or power off.': 'Chaîne Homebrew, Menu Wii, Priiloader ou extinction.',
    'System titles cannot be deleted.': 'Les titres système ne peuvent pas être supprimés.',
    'Reading titles...': 'Lecture des titres...',
    'Reading folders...': 'Lecture des dossiers...',
    'Disc game saves': 'Sauvegardes de jeux sur disque',
    'System channels': 'Chaînes système',
    'Hidden titles': 'Titres masqués',
    'Other titles': 'Autres titres',
    'Emulated + Wii': 'Émulée + Wii',
})
T.update({
})
KO.update({
})
FR.update({
})

# The CTGP-R updater's behavior reference, shown with the other credits.
T.update({
    "CTGP-R's channel // how CTGP-R signs its update files and hash lists (what the signature covers and the 48-byte filler pattern that stands in for it), read as documentation of behavior. The pattern and CTGP-R's public signing key are carried as data; no code is copied.": (
        "Canal de CTGP-R // cómo CTGP-R firma sus archivos de actualización y sus listas de hashes (qué cubre la firma y el patrón de relleno de 48 bytes que ocupa su lugar), consultado como documentación del comportamiento. El patrón y la clave pública de firma de CTGP-R se incluyen como datos; no se copió código.",
        "CTGP-Rのチャンネル // CTGP-Rが更新ファイルとハッシュ一覧に署名するしくみ（署名が対象とする範囲と、署名の代わりに入れる48バイトの固定パターン）を、動作の資料として参照しました。このパターンとCTGP-Rの公開署名キーはデータとして収録しています。コードはコピーしていません。",
        "Canal do CTGP-R // como o CTGP-R assina seus arquivos de atualização e suas listas de hashes (o que a assinatura cobre e o padrão de preenchimento de 48 bytes que ocupa o lugar dela), consultado como documentação do comportamento. O padrão e a chave pública de assinatura do CTGP-R são incluídos como dados; nenhum código foi copiado.",
        "Canale di CTGP-R // come CTGP-R firma i file di aggiornamento e le liste di hash (cosa copre la firma e il motivo di riempimento di 48 byte che ne prende il posto), consultato come documentazione del comportamento. Il motivo e la chiave pubblica di firma di CTGP-R sono inclusi come dati; nessun codice è stato copiato.",
    ),
})
KO.update({
    "CTGP-R's channel // how CTGP-R signs its update files and hash lists (what the signature covers and the 48-byte filler pattern that stands in for it), read as documentation of behavior. The pattern and CTGP-R's public signing key are carried as data; no code is copied.": "CTGP-R 채널 // CTGP-R이 업데이트 파일과 해시 목록에 서명하는 방식(서명이 다루는 범위와 서명 자리에 넣는 48바이트 고정 패턴)을 동작 문서로 참고했습니다. 이 패턴과 CTGP-R의 공개 서명 키는 데이터로 포함되어 있으며, 코드는 복사하지 않았습니다.",
})
FR.update({
    "CTGP-R's channel // how CTGP-R signs its update files and hash lists (what the signature covers and the 48-byte filler pattern that stands in for it), read as documentation of behavior. The pattern and CTGP-R's public signing key are carried as data; no code is copied.": "Chaîne de CTGP-R // comment CTGP-R signe ses fichiers de mise à jour et ses listes de hachages (ce que couvre la signature et le motif de remplissage de 48 octets qui la remplace), consulté comme documentation du comportement. Le motif et la clé publique de signature de CTGP-R sont repris comme données ; aucun code n’a été copié.",
})

# The CTGP-R updater: a waiting update the hash lists can't vouch for (the
# sentences the notice is built from), and the native launch not starting
# CTGP-R's channel.
T.update({
    "The CTGP-R update on the SD card is for {1}, but this card's hash lists are for {2}, which is older, so its files can't be checked.": (
        'La actualización de CTGP-R de la tarjeta SD es para {1}, pero las listas de hashes de esta tarjeta son para {2}, que es más antigua, así que sus archivos no se pueden comprobar.',
        'SDカードにあるCTGP-Rの更新は{1}用ですが、このカードのハッシュ一覧はそれより古い{2}用のため、ファイルを確認できません。',
        'A atualização do CTGP-R no cartão SD é para {1}, mas as listas de hashes deste cartão são para {2}, que é mais antiga, então os arquivos dela não podem ser verificados.',
        "L'aggiornamento di CTGP-R sulla scheda SD è per {1}, ma le liste di hash di questa scheda sono per {2}, che è più vecchia, quindi i suoi file non possono essere verificati."),
    "The CTGP-R update on the SD card can't be checked against this card's hash lists: they don't vouch for one of its files.": (
        'La actualización de CTGP-R de la tarjeta SD no se puede comprobar con las listas de hashes de esta tarjeta: no confirman uno de sus archivos.',
        'SDカードにあるCTGP-Rの更新は、このカードのハッシュ一覧では確認できません。一覧が更新のファイルの一つと合いません。',
        'A atualização do CTGP-R no cartão SD não pode ser verificada com as listas de hashes deste cartão: elas não confirmam um dos arquivos dela.',
        "L'aggiornamento di CTGP-R sulla scheda SD non può essere verificato con le liste di hash di questa scheda: non confermano uno dei suoi file."),
    'The update server had no newer hash lists for it.': (
        'El servidor de actualizaciones no tenía listas de hashes más nuevas para ella.',
        '更新サーバーに、これ用の新しいハッシュ一覧はありませんでした。',
        'O servidor de atualizações não tinha listas de hashes mais novas para ela.',
        'Il server degli aggiornamenti non aveva liste di hash più recenti per questo.'),
    'Downloads are off, so RiftWii did not ask the update server for newer ones. Turn Downloads on and play again.': (
        'Las descargas están desactivadas, así que RiftWii no pidió listas más nuevas al servidor de actualizaciones. Activa las descargas y juega de nuevo.',
        'ダウンロードがオフなので、RiftWiiは新しい一覧を更新サーバーに問い合わせませんでした。ダウンロードをオンにして、もう一度プレイしてください。',
        'Os downloads estão desativados, então o RiftWii não pediu listas mais novas ao servidor de atualizações. Ative os downloads e jogue de novo.',
        'I download sono disattivati, quindi RiftWii non ha chiesto liste più recenti al server degli aggiornamenti. Attiva i download e gioca di nuovo.'),
    'RiftWii could not reach the update server to ask for newer ones. Try again later.': (
        'RiftWii no pudo conectar con el servidor de actualizaciones para pedir listas más nuevas. Inténtalo más tarde.',
        'RiftWiiは更新サーバーに接続できず、新しい一覧を問い合わせられませんでした。あとでもう一度試してください。',
        'O RiftWii não conseguiu falar com o servidor de atualizações para pedir listas mais novas. Tente de novo mais tarde.',
        'RiftWii non è riuscito a contattare il server degli aggiornamenti per chiedere liste più recenti. Riprova più tardi.'),
    'RiftWii could not download or read what the update server offered.': (
        'RiftWii no pudo descargar o leer lo que ofreció el servidor de actualizaciones.',
        'RiftWiiは、更新サーバーが示したものをダウンロードまたは読み取れませんでした。',
        'O RiftWii não conseguiu baixar ou ler o que o servidor de atualizações ofereceu.',
        'RiftWii non è riuscito a scaricare o leggere ciò che il server degli aggiornamenti ha offerto.'),
    'The update server offered an update that is not newer, and no newer hash lists.': (
        'El servidor de actualizaciones ofreció una actualización que no es más nueva, y ninguna lista de hashes más nueva.',
        '更新サーバーが示したのは新しくない更新で、新しいハッシュ一覧はありませんでした。',
        'O servidor de atualizações ofereceu uma atualização que não é mais nova, e nenhuma lista de hashes mais nova.',
        'Il server degli aggiornamenti ha offerto un aggiornamento non più recente, e nessuna lista di hash più recente.'),
    "RiftWii got a newer update from the update server, but it still can't be checked.": (
        'RiftWii recibió una actualización más nueva del servidor de actualizaciones, pero aún no se puede comprobar.',
        'RiftWiiは更新サーバーから新しい更新を受け取りましたが、それでも確認できません。',
        'O RiftWii recebeu uma atualização mais nova do servidor de atualizações, mas ela ainda não pode ser verificada.',
        'RiftWii ha ricevuto un aggiornamento più recente dal server degli aggiornamenti, ma non può ancora essere verificato.'),
    "CTGP-R's own channel can update CTGP-R: start CTGP-R through it once (if ctgpnative.txt is next to boot.dol, delete it first). CTGP-R starts now without the update.": (
        'El canal propio de CTGP-R puede actualizar CTGP-R: inicia CTGP-R por él una vez (si ctgpnative.txt está junto a boot.dol, bórralo antes). CTGP-R se inicia ahora sin la actualización.',
        'CTGP-R自身のチャンネルならCTGP-Rを更新できます。一度そのチャンネルからCTGP-Rを起動してください（ctgpnative.txtがboot.dolの隣にあるときは、先に削除します）。CTGP-Rは更新なしで起動します。',
        'O próprio canal do CTGP-R pode atualizar o CTGP-R: inicie o CTGP-R por ele uma vez (se o ctgpnative.txt estiver ao lado do boot.dol, apague-o antes). O CTGP-R inicia agora sem a atualização.',
        "Il canale di CTGP-R può aggiornare CTGP-R: avvia CTGP-R da lì una volta (se ctgpnative.txt è accanto a boot.dol, eliminalo prima). CTGP-R si avvia ora senza l'aggiornamento."),
    "CTGP-R's channel has to install the next update, but ctgpnative.txt makes RiftWii start CTGP-R itself. To update: choose Back, delete ctgpnative.txt from the SD card and start CTGP-R again. Or choose Play anyway.": (
        'El canal de CTGP-R tiene que instalar la siguiente actualización, pero ctgpnative.txt hace que RiftWii inicie CTGP-R por su cuenta. Para actualizar: elige Atrás, borra ctgpnative.txt de la tarjeta SD y vuelve a iniciar CTGP-R. O elige Jugar igualmente.',
        '次の更新はCTGP-Rのチャンネルがインストールする必要がありますが、ctgpnative.txtがあるため、RiftWiiがCTGP-Rを直接起動します。更新するには「もどる」を選び、SDカードからctgpnative.txtを削除して、CTGP-Rをもう一度起動してください。このまま起動するには「そのまま遊ぶ」を選びます。',
        'O canal do CTGP-R precisa instalar a próxima atualização, mas o ctgpnative.txt faz o RiftWii iniciar o CTGP-R por conta própria. Para atualizar: escolha Voltar, apague o ctgpnative.txt do cartão SD e inicie o CTGP-R de novo. Ou escolha Jogar mesmo assim.',
        'Il canale di CTGP-R deve installare il prossimo aggiornamento, ma ctgpnative.txt fa avviare CTGP-R direttamente da RiftWii. Per aggiornare: scegli Indietro, elimina ctgpnative.txt dalla scheda SD e avvia di nuovo CTGP-R. Oppure scegli Gioca comunque.'),
    "CTGP-R was updated as far as RiftWii can. CTGP-R's channel has to install the next update, but ctgpnative.txt makes RiftWii start CTGP-R itself. To finish: choose Back, delete ctgpnative.txt from the SD card and start CTGP-R again. Or choose Play anyway.": (
        'CTGP-R se actualizó hasta donde RiftWii puede. El canal de CTGP-R tiene que instalar la siguiente actualización, pero ctgpnative.txt hace que RiftWii inicie CTGP-R por su cuenta. Para terminar: elige Atrás, borra ctgpnative.txt de la tarjeta SD y vuelve a iniciar CTGP-R. O elige Jugar igualmente.',
        'CTGP-RはRiftWiiができるところまで更新されました。次の更新はCTGP-Rのチャンネルがインストールする必要がありますが、ctgpnative.txtがあるため、RiftWiiがCTGP-Rを直接起動します。続けるには「もどる」を選び、SDカードからctgpnative.txtを削除して、CTGP-Rをもう一度起動してください。このまま起動するには「そのまま遊ぶ」を選びます。',
        'O CTGP-R foi atualizado até onde o RiftWii consegue. O canal do CTGP-R precisa instalar a próxima atualização, mas o ctgpnative.txt faz o RiftWii iniciar o CTGP-R por conta própria. Para concluir: escolha Voltar, apague o ctgpnative.txt do cartão SD e inicie o CTGP-R de novo. Ou escolha Jogar mesmo assim.',
        'CTGP-R è stato aggiornato fin dove RiftWii può arrivare. Il canale di CTGP-R deve installare il prossimo aggiornamento, ma ctgpnative.txt fa avviare CTGP-R direttamente da RiftWii. Per finire: scegli Indietro, elimina ctgpnative.txt dalla scheda SD e avvia di nuovo CTGP-R. Oppure scegli Gioca comunque.'),
})
KO.update({
    "The CTGP-R update on the SD card is for {1}, but this card's hash lists are for {2}, which is older, so its files can't be checked.": 'SD 카드의 CTGP-R 업데이트는 {1}용이지만, 이 카드의 해시 목록은 그보다 오래된 {2}용이라서 파일을 확인할 수 없습니다.',
    "The CTGP-R update on the SD card can't be checked against this card's hash lists: they don't vouch for one of its files.": 'SD 카드의 CTGP-R 업데이트를 이 카드의 해시 목록으로 확인할 수 없습니다. 목록이 업데이트 파일 중 하나와 맞지 않습니다.',
    'The update server had no newer hash lists for it.': '업데이트 서버에 이 업데이트용 더 새로운 해시 목록이 없었습니다.',
    'Downloads are off, so RiftWii did not ask the update server for newer ones. Turn Downloads on and play again.': '다운로드가 꺼져 있어서 RiftWii가 업데이트 서버에 더 새로운 목록을 요청하지 않았습니다. 다운로드를 켜고 다시 플레이하세요.',
    'RiftWii could not reach the update server to ask for newer ones. Try again later.': 'RiftWii가 업데이트 서버에 연결하지 못해 더 새로운 목록을 요청하지 못했습니다. 나중에 다시 시도하세요.',
    'RiftWii could not download or read what the update server offered.': 'RiftWii가 업데이트 서버가 제공한 것을 다운로드하거나 읽지 못했습니다.',
    'The update server offered an update that is not newer, and no newer hash lists.': '업데이트 서버가 제공한 것은 더 새롭지 않은 업데이트였고, 더 새로운 해시 목록은 없었습니다.',
    "RiftWii got a newer update from the update server, but it still can't be checked.": 'RiftWii가 업데이트 서버에서 더 새로운 업데이트를 받았지만 여전히 확인할 수 없습니다.',
    "CTGP-R's own channel can update CTGP-R: start CTGP-R through it once (if ctgpnative.txt is next to boot.dol, delete it first). CTGP-R starts now without the update.": 'CTGP-R 자체 채널은 CTGP-R을 업데이트할 수 있습니다. 그 채널로 CTGP-R을 한 번 실행하세요(ctgpnative.txt가 boot.dol 옆에 있으면 먼저 삭제하세요). CTGP-R은 업데이트 없이 지금 실행됩니다.',
    "CTGP-R's channel has to install the next update, but ctgpnative.txt makes RiftWii start CTGP-R itself. To update: choose Back, delete ctgpnative.txt from the SD card and start CTGP-R again. Or choose Play anyway.": '다음 업데이트는 CTGP-R 채널이 설치해야 하지만, ctgpnative.txt 때문에 RiftWii가 CTGP-R을 직접 실행합니다. 업데이트하려면 뒤로를 선택하고 SD 카드에서 ctgpnative.txt를 삭제한 뒤 CTGP-R을 다시 실행하세요. 또는 그대로 플레이를 선택하세요.',
    "CTGP-R was updated as far as RiftWii can. CTGP-R's channel has to install the next update, but ctgpnative.txt makes RiftWii start CTGP-R itself. To finish: choose Back, delete ctgpnative.txt from the SD card and start CTGP-R again. Or choose Play anyway.": 'CTGP-R은 RiftWii가 할 수 있는 만큼 업데이트되었습니다. 다음 업데이트는 CTGP-R 채널이 설치해야 하지만, ctgpnative.txt 때문에 RiftWii가 CTGP-R을 직접 실행합니다. 끝내려면 뒤로를 선택하고 SD 카드에서 ctgpnative.txt를 삭제한 뒤 CTGP-R을 다시 실행하세요. 또는 그대로 플레이를 선택하세요.',
})
FR.update({
    "The CTGP-R update on the SD card is for {1}, but this card's hash lists are for {2}, which is older, so its files can't be checked.": 'La mise à jour de CTGP-R sur la carte SD est pour {1}, mais les listes de hachages de cette carte sont pour {2}, qui est plus ancienne, donc ses fichiers ne peuvent pas être vérifiés.',
    "The CTGP-R update on the SD card can't be checked against this card's hash lists: they don't vouch for one of its files.": "La mise à jour de CTGP-R sur la carte SD ne peut pas être vérifiée avec les listes de hachages de cette carte : elles ne confirment pas l'un de ses fichiers.",
    'The update server had no newer hash lists for it.': "Le serveur de mises à jour n'avait pas de listes de hachages plus récentes pour elle.",
    'Downloads are off, so RiftWii did not ask the update server for newer ones. Turn Downloads on and play again.': "Les téléchargements sont désactivés, donc RiftWii n'a pas demandé de listes plus récentes au serveur de mises à jour. Activez les téléchargements et rejouez.",
    'RiftWii could not reach the update server to ask for newer ones. Try again later.': "RiftWii n'a pas pu joindre le serveur de mises à jour pour demander des listes plus récentes. Réessayez plus tard.",
    'RiftWii could not download or read what the update server offered.': "RiftWii n'a pas pu télécharger ou lire ce que le serveur de mises à jour proposait.",
    'The update server offered an update that is not newer, and no newer hash lists.': "Le serveur de mises à jour a proposé une mise à jour qui n'est pas plus récente, et aucune liste de hachages plus récente.",
    "RiftWii got a newer update from the update server, but it still can't be checked.": 'RiftWii a reçu une mise à jour plus récente du serveur de mises à jour, mais elle ne peut toujours pas être vérifiée.',
    "CTGP-R's own channel can update CTGP-R: start CTGP-R through it once (if ctgpnative.txt is next to boot.dol, delete it first). CTGP-R starts now without the update.": "La chaîne de CTGP-R peut mettre CTGP-R à jour : lancez CTGP-R par elle une fois (si ctgpnative.txt se trouve à côté de boot.dol, supprimez-le d'abord). CTGP-R démarre maintenant sans la mise à jour.",
    "CTGP-R's channel has to install the next update, but ctgpnative.txt makes RiftWii start CTGP-R itself. To update: choose Back, delete ctgpnative.txt from the SD card and start CTGP-R again. Or choose Play anyway.": 'La chaîne de CTGP-R doit installer la prochaine mise à jour, mais ctgpnative.txt fait que RiftWii lance CTGP-R lui-même. Pour mettre à jour : choisissez Retour, supprimez ctgpnative.txt de la carte SD et relancez CTGP-R. Ou choisissez Jouer quand même.',
    "CTGP-R was updated as far as RiftWii can. CTGP-R's channel has to install the next update, but ctgpnative.txt makes RiftWii start CTGP-R itself. To finish: choose Back, delete ctgpnative.txt from the SD card and start CTGP-R again. Or choose Play anyway.": 'CTGP-R a été mis à jour aussi loin que RiftWii le peut. La chaîne de CTGP-R doit installer la prochaine mise à jour, mais ctgpnative.txt fait que RiftWii lance CTGP-R lui-même. Pour terminer : choisissez Retour, supprimez ctgpnative.txt de la carte SD et relancez CTGP-R. Ou choisissez Jouer quand même.',
})

# Downloaded saves. Keep these messages short enough for the existing row
# pages and progress popups on both television aspect ratios.
T.update({
    "Get a save": ("Descargar partida", "セーブをダウンロード", "Baixar um save", "Scarica un salvataggio"),
    "Download a save for this game. The current save is backed up first.": (
        "Descarga una partida para este juego. Primero se guarda una copia de la actual.",
        "このゲームのセーブをダウンロードします。今のセーブは先にコピーを残します。",
        "Baixe um save para este jogo. Uma cópia do atual é guardada antes.",
        "Scarica un salvataggio per questo gioco. Prima viene conservata una copia di quello attuale."),
    "Installing the save...": ("Instalando la partida...", "セーブをインストール中...", "Instalando o save...", "Installazione del salvataggio..."),
    "The save list could not be downloaded. Check the connection and try again.": (
        "No se pudo descargar la lista de partidas. Comprueba la conexión e inténtalo de nuevo.",
        "セーブの一覧をダウンロードできませんでした。接続を確認して、もう一度お試しください。",
        "Não foi possível baixar a lista de saves. Verifique a conexão e tente de novo.",
        "Impossibile scaricare l'elenco dei salvataggi. Controlla la connessione e riprova."),
    "There are no saves listed for this version of the game yet.": (
        "Aún no hay partidas en la lista para esta versión del juego.",
        "このバージョンのゲームのセーブはまだ一覧にありません。",
        "Ainda não há saves na lista para esta versão do jogo.",
        "Non ci sono ancora salvataggi per questa versione del gioco."),
    "This save needs to be extracted on a PC first. Source: {1}": (
        "Esta partida se debe extraer primero en un PC. Fuente: {1}",
        "このセーブは先にPCで展開する必要があります。入手先: {1}",
        "Este save precisa ser extraído em um PC primeiro. Fonte: {1}",
        "Questo salvataggio va prima estratto su PC. Fonte: {1}"),
    "Choose a RiftWii SD memory card in Options before installing a download.": (
        "Elige una tarjeta de memoria de RiftWii en SD en Opciones antes de instalar una descarga.",
        "インストールする前に、オプションでRiftWiiのSDメモリーカードを選んでください。",
        "Escolha um cartão de memória do RiftWii no SD em Opções antes de instalar um download.",
        "Scegli una scheda di memoria RiftWii su SD nelle Opzioni prima di installare un download."),
    "Downloads go only to emulated NAND, never to the Wii. Choose an SD or emulated NAND save location first.": (
        "Las descargas solo van a la NAND emulada, nunca a la Wii. Elige primero una ubicación de partidas en SD o NAND emulada.",
        "ダウンロード先は仮想NANDのみで、Wii本体には書き込みません。先にSDか仮想NANDをセーブ先に選んでください。",
        "Downloads vão apenas para a NAND emulada, nunca para o Wii. Primeiro escolha um local de saves no SD ou na NAND emulada.",
        "I download vanno solo nella NAND emulata, mai sulla Wii. Scegli prima una posizione dei salvataggi su SD o NAND emulata."),
    "Install {1} in {2}? Any save it replaces is backed up first.": (
        "¿Instalar {1} en {2}? Primero se guarda una copia de cualquier partida que se reemplace.",
        "{1}を{2}にインストールしますか？置き換えるセーブは先にコピーを残します。",
        "Instalar {1} em {2}? Uma cópia de qualquer save substituído é guardada antes.",
        "Installare {1} in {2}? Prima viene conservata una copia dei salvataggi sostituiti."),
    "The save could not be installed: {1}": (
        "No se pudo instalar la partida: {1}",
        "セーブをインストールできませんでした: {1}",
        "Não foi possível instalar o save: {1}",
        "Impossibile installare il salvataggio: {1}"),
    "The save is installed.": ("La partida está instalada.", "セーブをインストールしました。", "O save foi instalado.", "Il salvataggio è installato."),
    "The save is installed. Your previous save is kept next to it as {1}.": (
        "La partida está instalada. La anterior se conserva a su lado como {1}.",
        "セーブをインストールしました。前のセーブは{1}として隣に残しています。",
        "O save foi instalado. O anterior está guardado ao lado como {1}.",
        "Il salvataggio è installato. Quello precedente è conservato accanto come {1}."),
    "A game on a disc can't use an emulated NAND on the USB drive. Choose a save location on the SD card first.": (
        "Un juego en disco no puede usar una NAND emulada en la unidad USB. Elige primero una ubicación de partidas en la tarjeta SD.",
        "ディスクのゲームはUSBドライブのエミュNANDを使えません。先にSDカードのセーブ場所を選んでください。",
        "Um jogo em disco não pode usar uma NAND emulada na unidade USB. Escolha primeiro um local de saves no cartão SD.",
        "Un gioco su disco non può usare una NAND emulata sull'unità USB. Scegli prima una posizione dei salvataggi sulla scheda SD."),
    "The save is installed. The memory card was backed up first ({1}).": (
        "La partida está instalada. Antes se hizo una copia de la tarjeta de memoria ({1}).",
        "セーブをインストールしました。先にメモリーカードをバックアップしました ({1})。",
        "O save foi instalado. Antes foi feita uma cópia do cartão de memória ({1}).",
        "Il salvataggio è installato. Prima è stata fatta una copia della memory card ({1})."),
})
KO.update({
    "Get a save": "세이브 받기",
    "Download a save for this game. The current save is backed up first.": "이 게임의 세이브를 받습니다. 현재 세이브는 먼저 백업합니다.",
    "Checking the download...": "다운로드 확인 중...",
    "Installing the save...": "세이브 설치 중...",
    "The save list could not be downloaded. Check the connection and try again.": "세이브 목록을 받지 못했습니다. 연결을 확인하고 다시 시도하세요.",
    "There are no saves listed for this version of the game yet.": "이 버전의 게임에 맞는 세이브가 아직 목록에 없습니다.",
    "This save needs to be extracted on a PC first. Source: {1}": "이 세이브는 먼저 PC에서 압축을 풀어야 합니다. 출처: {1}",
    "Choose a RiftWii SD memory card in Options before installing a download.": "다운로드를 설치하기 전에 옵션에서 RiftWii SD 메모리 카드를 선택하세요.",
    "Downloads go only to emulated NAND, never to the Wii. Choose an SD or emulated NAND save location first.": "다운로드는 에뮬레이트 NAND에만 저장하며 Wii에는 쓰지 않습니다. 먼저 SD 또는 에뮬레이트 NAND 세이브 위치를 선택하세요.",
    "Install {1} in {2}? Any save it replaces is backed up first.": "{1}을(를) {2}에 설치할까요? 교체할 세이브는 먼저 백업합니다.",
    "The save could not be installed: {1}": "세이브를 설치하지 못했습니다: {1}",
    "The save is installed.": "세이브가 설치되었습니다.",
    "The save is installed. Your previous save is kept next to it as {1}.": "세이브가 설치되었습니다. 이전 세이브는 옆에 {1}(으)로 보관됩니다.",
    "The save is installed. The memory card was backed up first ({1}).": "세이브가 설치되었습니다. 먼저 메모리 카드를 백업했습니다 ({1}).",
    "A game on a disc can't use an emulated NAND on the USB drive. Choose a save location on the SD card first.": "디스크 게임은 USB 드라이브의 에뮬레이트 NAND를 사용할 수 없습니다. 먼저 SD 카드의 세이브 위치를 선택하세요.",
})
FR.update({
    "Get a save": "Obtenir une sauvegarde",
    "Download a save for this game. The current save is backed up first.": "Télécharger une sauvegarde pour ce jeu. Une copie de l'actuelle est conservée avant.",
    "Checking the download...": "Vérification du téléchargement...",
    "Installing the save...": "Installation de la sauvegarde...",
    "The save list could not be downloaded. Check the connection and try again.": "Impossible de télécharger la liste des sauvegardes. Vérifiez la connexion et réessayez.",
    "There are no saves listed for this version of the game yet.": "Aucune sauvegarde n'est encore proposée pour cette version du jeu.",
    "This save needs to be extracted on a PC first. Source: {1}": "Cette sauvegarde doit d'abord être extraite sur PC. Source : {1}",
    "Choose a RiftWii SD memory card in Options before installing a download.": "Choisissez une carte mémoire RiftWii sur SD dans Options avant d'installer un téléchargement.",
    "Downloads go only to emulated NAND, never to the Wii. Choose an SD or emulated NAND save location first.": "Les téléchargements vont uniquement dans la NAND émulée, jamais sur la Wii. Choisissez d'abord un emplacement sur SD ou NAND émulée.",
    "Install {1} in {2}? Any save it replaces is backed up first.": "Installer {1} dans {2} ? Une copie de toute sauvegarde remplacée est conservée avant.",
    "The save could not be installed: {1}": "Impossible d'installer la sauvegarde : {1}",
    "The save is installed.": "La sauvegarde est installée.",
    "The save is installed. Your previous save is kept next to it as {1}.": "La sauvegarde est installée. La précédente est conservée à côté sous le nom {1}.",
    "The save is installed. The memory card was backed up first ({1}).": "La sauvegarde est installée. La carte mémoire a d'abord été copiée ({1}).",
    "A game on a disc can't use an emulated NAND on the USB drive. Choose a save location on the SD card first.": "Un jeu sur disque ne peut pas utiliser une NAND émulée sur le disque USB. Choisissez d'abord un emplacement de sauvegarde sur la carte SD.",
})


# Manage emulated NAND > Miis: the two-sided Mii page.
T.update({
    "{1} is copied into the emulated NAND, where it replaces its own older copy if there is one. A backup of the emulated NAND's Miis is kept first.": ('{1} se copia en la NAND emulada, donde sustituye su copia anterior si la hay. Antes se guarda una copia de los Miis de la NAND emulada.', '{1}を仮想NANDにコピーします。古いコピーがあれば置き換えます。先に仮想NANDのMiiのバックアップを保存します。', '{1} é copiado para a NAND emulada, onde substitui a cópia antiga dele, se houver. Uma cópia dos Miis da NAND emulada é guardada antes.', "{1} viene copiato nella NAND emulata, dove sostituisce la sua copia precedente se c'è. Prima viene salvata una copia dei Mii della NAND emulata."),
    'Copy all': ('Copiar todos', 'すべてコピー', 'Copiar todos', 'Copia tutti'),
    '(no name)': ('(sin nombre)', '(名前なし)', '(sem nome)', '(senza nome)'),
    'A Mii in the emulated NAND. Press A to copy it to the Wii or remove it.': ('Un Mii de la NAND emulada. Pulsa A para copiarlo a la Wii o quitarlo.', '仮想NANDのMiiです。Aボタンで、Wiiへコピーするか削除できます。', 'Um Mii da NAND emulada. Aperte A para copiá-lo para o Wii ou removê-lo.', 'Un Mii della NAND emulata. Premi A per copiarlo sulla Wii o rimuoverlo.'),
    'A Mii on the Wii. Press A to copy it to the emulated NAND.': ('Un Mii de la Wii. Pulsa A para copiarlo a la NAND emulada.', 'Wii本体のMiiです。Aボタンで仮想NANDへコピーします。', 'Um Mii do Wii. Aperte A para copiá-lo para a NAND emulada.', 'Un Mii della Wii. Premi A per copiarlo nella NAND emulata.'),
    'Copy to the Wii': ('Copiar a la Wii', 'Wiiへコピー', 'Copiar para o Wii', 'Copia sulla Wii'),
    'Copy to the emulated NAND': ('Copiar a la NAND emulada', '仮想NANDへコピー', 'Copiar para a NAND emulada', 'Copia nella NAND emulata'),
    'In the emulated NAND': ('En la NAND emulada', '仮想NAND', 'Na NAND emulada', 'Nella NAND emulata'),
    'Miis': ('Miis', 'Mii', 'Miis', 'Mii'),
    'No Miis': ('No hay Miis', 'Miiがいません', 'Nenhum Mii', 'Nessun Mii'),
    'Other side': ('Otro lado', '反対側', 'Outro lado', 'Altro lato'),
    "Puts this Mii in the Wii's own memory, or updates its copy there. Your other Miis stay.": ('Pone este Mii en la memoria de la Wii, o actualiza su copia allí. Tus otros Miis se quedan.', 'このMiiをWii本体のメモリーに入れるか、そこにあるコピーを更新します。ほかのMiiはそのままです。', 'Coloca este Mii na memória do Wii, ou atualiza a cópia dele lá. Seus outros Miis ficam.', 'Mette questo Mii nella memoria della Wii, o ne aggiorna la copia lì. Gli altri Mii restano.'),
    "Puts this Mii in the emulated NAND, or updates its copy there. The Wii's own Miis are not changed.": ('Pone este Mii en la NAND emulada, o actualiza su copia allí. Los Miis de la Wii no cambian.', 'このMiiを仮想NANDに入れるか、そこにあるコピーを更新します。Wii本体のMiiは変わりません。', 'Coloca este Mii na NAND emulada, ou atualiza a cópia dele lá. Os Miis do Wii não mudam.', 'Mette questo Mii nella NAND emulata, o ne aggiorna la copia lì. I Mii della Wii non cambiano.'),
    'Reading Miis...': ('Leyendo los Miis...', 'Miiを読み込んでいます...', 'Lendo os Miis...', 'Lettura dei Mii...'),
    'Remove from the emulated NAND': ('Quitar de la NAND emulada', '仮想NANDから削除', 'Remover da NAND emulada', 'Rimuovi dalla NAND emulata'),
    "Replaces all the Wii's Miis with the emulated NAND's. A backup is kept first.": ('Sustituye todos los Miis de la Wii por los de la NAND emulada. Antes se guarda una copia.', 'Wii本体のMiiをすべて仮想NANDのMiiに置き換えます。先にバックアップを保存します。', 'Substitui todos os Miis do Wii pelos da NAND emulada. Uma cópia é guardada antes.', 'Sostituisce tutti i Mii della Wii con quelli della NAND emulata. Prima viene salvata una copia.'),
    "Replaces all the emulated NAND's Miis with the Wii's. A backup is kept first.": ('Sustituye todos los Miis de la NAND emulada por los de la Wii. Antes se guarda una copia.', '仮想NANDのMiiをすべてWii本体のMiiに置き換えます。先にバックアップを保存します。', 'Substitui todos os Miis da NAND emulada pelos do Wii. Uma cópia é guardada antes.', 'Sostituisce tutti i Mii della NAND emulata con quelli della Wii. Prima viene salvata una copia.'),
    "Takes this Mii out of the emulated NAND. The Wii's own Miis are not changed.": ('Quita este Mii de la NAND emulada. Los Miis de la Wii no cambian.', 'このMiiを仮想NANDから削除します。Wii本体のMiiは変わりません。', 'Remove este Mii da NAND emulada. Os Miis do Wii não mudam.', 'Rimuove questo Mii dalla NAND emulata. I Mii della Wii non cambiano.'),
    'The Mii could not be changed. See session.log for the reason.': ('No se pudo cambiar el Mii. Consulta session.log para ver el motivo.', 'Miiを変更できませんでした。理由はsession.logを確認してください。', 'Não foi possível alterar o Mii. Veja o motivo em session.log.', 'Impossibile modificare il Mii. Vedi session.log per il motivo.'),
    'The Miis could not be read. See session.log for the reason.': ('No se pudieron leer los Miis. Consulta session.log para ver el motivo.', 'Miiを読み込めませんでした。理由はsession.logを確認してください。', 'Não foi possível ler os Miis. Veja o motivo em session.log.', 'Impossibile leggere i Mii. Vedi session.log per il motivo.'),
    'The Wii has no Miis.': ('La Wii no tiene Miis.', 'Wii本体にMiiがいません。', 'O Wii não tem Miis.', 'La Wii non ha Mii.'),
    "The Wii's Miis and this emulated NAND's side by side: copy one or all of them either way.": ('Los Miis de la Wii y los de esta NAND emulada uno al lado del otro: copia uno o todos en cualquier sentido.', 'Wii本体とこの仮想NANDのMiiを並べて表示します。1人ずつでも全員でも、どちらの向きにもコピーできます。', 'Os Miis do Wii e os desta NAND emulada lado a lado: copie um ou todos em qualquer direção.', 'I Mii della Wii e quelli di questa NAND emulata affiancati: copiane uno o tutti in entrambe le direzioni.'),
    'The emulated NAND has no Miis yet.': ('La NAND emulada aún no tiene Miis.', '仮想NANDにはまだMiiがいません。', 'A NAND emulada ainda não tem Miis.', 'La NAND emulata non ha ancora Mii.'),
    "This writes {1} into the Wii's own memory. A backup of the Wii's Miis is kept in the emulated NAND folder first. Keep the Wii turned on until it finishes.": ('Esto escribe {1} en la memoria de la Wii. Antes se guarda una copia de los Miis de la Wii en la carpeta de la NAND emulada. No apagues la Wii hasta terminar.', '{1}をWii本体のメモリーに書き込みます。先にWii本体のMiiのバックアップを仮想NANDのフォルダに保存します。終わるまでWiiの電源を切らないでください。', 'Isto grava {1} na memória do Wii. Uma cópia dos Miis do Wii é guardada antes na pasta da NAND emulada. Mantenha o Wii ligado até terminar.', 'Questo scrive {1} nella memoria della Wii. Prima viene salvata una copia dei Mii della Wii nella cartella della NAND emulata. Lascia la Wii accesa fino alla fine.'),
    '{1} is taken out of the emulated NAND. A backup of its Miis is kept first.': ('{1} se quita de la NAND emulada. Antes se guarda una copia de sus Miis.', '{1}を仮想NANDから削除します。先にMiiのバックアップを保存します。', '{1} é removido da NAND emulada. Uma cópia dos Miis dela é guardada antes.', '{1} viene rimosso dalla NAND emulata. Prima viene salvata una copia dei suoi Mii.'),
})
KO.update({
    "{1} is copied into the emulated NAND, where it replaces its own older copy if there is one. A backup of the emulated NAND's Miis is kept first.": '{1}을(를) 에뮬레이트 NAND에 복사합니다. 이전 사본이 있으면 바꿉니다. 먼저 에뮬레이트 NAND의 Mii 백업을 보관합니다.',
    'Copy all': '모두 복사',
    '(no name)': '(이름 없음)',
    'A Mii in the emulated NAND. Press A to copy it to the Wii or remove it.': '에뮬레이트 NAND의 Mii입니다. A 버튼으로 Wii에 복사하거나 삭제합니다.',
    'A Mii on the Wii. Press A to copy it to the emulated NAND.': 'Wii 본체의 Mii입니다. A 버튼으로 에뮬레이트 NAND에 복사합니다.',
    'Copy to the Wii': 'Wii로 복사',
    'Copy to the emulated NAND': '에뮬레이트 NAND로 복사',
    'In the emulated NAND': '에뮬레이트 NAND',
    'Miis': 'Mii',
    'No Miis': 'Mii 없음',
    'Other side': '반대쪽',
    "Puts this Mii in the Wii's own memory, or updates its copy there. Your other Miis stay.": '이 Mii를 Wii 본체 메모리에 넣거나 그곳의 사본을 업데이트합니다. 다른 Mii는 그대로입니다.',
    "Puts this Mii in the emulated NAND, or updates its copy there. The Wii's own Miis are not changed.": '이 Mii를 에뮬레이트 NAND에 넣거나 그곳의 사본을 업데이트합니다. Wii 본체의 Mii는 바뀌지 않습니다.',
    'Reading Miis...': 'Mii를 읽는 중...',
    'Remove from the emulated NAND': '에뮬레이트 NAND에서 삭제',
    "Replaces all the Wii's Miis with the emulated NAND's. A backup is kept first.": 'Wii 본체의 Mii를 모두 에뮬레이트 NAND의 Mii로 바꿉니다. 먼저 백업을 보관합니다.',
    "Replaces all the emulated NAND's Miis with the Wii's. A backup is kept first.": '에뮬레이트 NAND의 Mii를 모두 Wii 본체의 Mii로 바꿉니다. 먼저 백업을 보관합니다.',
    "Takes this Mii out of the emulated NAND. The Wii's own Miis are not changed.": '이 Mii를 에뮬레이트 NAND에서 삭제합니다. Wii 본체의 Mii는 바뀌지 않습니다.',
    'The Mii could not be changed. See session.log for the reason.': 'Mii를 바꾸지 못했습니다. 이유는 session.log를 확인하세요.',
    'The Miis could not be read. See session.log for the reason.': 'Mii를 읽지 못했습니다. 이유는 session.log를 확인하세요.',
    'The Wii has no Miis.': 'Wii 본체에 Mii가 없습니다.',
    "The Wii's Miis and this emulated NAND's side by side: copy one or all of them either way.": 'Wii 본체와 이 에뮬레이트 NAND의 Mii를 나란히 보여 줍니다. 하나씩 또는 전부를 어느 쪽으로든 복사할 수 있습니다.',
    'The emulated NAND has no Miis yet.': '에뮬레이트 NAND에 아직 Mii가 없습니다.',
    "This writes {1} into the Wii's own memory. A backup of the Wii's Miis is kept in the emulated NAND folder first. Keep the Wii turned on until it finishes.": '{1}을(를) Wii 본체 메모리에 씁니다. 먼저 Wii의 Mii 백업을 에뮬레이트 NAND 폴더에 보관합니다. 끝날 때까지 Wii를 끄지 마세요.',
    '{1} is taken out of the emulated NAND. A backup of its Miis is kept first.': '{1}을(를) 에뮬레이트 NAND에서 삭제합니다. 먼저 Mii 백업을 보관합니다.',
})
FR.update({
    "{1} is copied into the emulated NAND, where it replaces its own older copy if there is one. A backup of the emulated NAND's Miis is kept first.": "{1} est copié dans la NAND émulée, où il remplace son ancienne copie s'il y en a une. Une copie des Mii de la NAND émulée est gardée avant.",
    'Copy all': 'Tout copier',
    '(no name)': '(sans nom)',
    'A Mii in the emulated NAND. Press A to copy it to the Wii or remove it.': 'Un Mii de la NAND émulée. Appuyez sur A pour le copier sur la Wii ou le retirer.',
    'A Mii on the Wii. Press A to copy it to the emulated NAND.': 'Un Mii de la Wii. Appuyez sur A pour le copier dans la NAND émulée.',
    'Copy to the Wii': 'Copier sur la Wii',
    'Copy to the emulated NAND': 'Copier dans la NAND émulée',
    'In the emulated NAND': 'Dans la NAND émulée',
    'Miis': 'Mii',
    'No Miis': 'Aucun Mii',
    'Other side': 'Autre côté',
    "Puts this Mii in the Wii's own memory, or updates its copy there. Your other Miis stay.": 'Met ce Mii dans la mémoire de la Wii, ou met à jour sa copie. Vos autres Mii restent.',
    "Puts this Mii in the emulated NAND, or updates its copy there. The Wii's own Miis are not changed.": 'Met ce Mii dans la NAND émulée, ou met à jour sa copie. Les Mii de la Wii ne changent pas.',
    'Reading Miis...': 'Lecture des Mii...',
    'Remove from the emulated NAND': 'Retirer de la NAND émulée',
    "Replaces all the Wii's Miis with the emulated NAND's. A backup is kept first.": 'Remplace tous les Mii de la Wii par ceux de la NAND émulée. Une copie est gardée avant.',
    "Replaces all the emulated NAND's Miis with the Wii's. A backup is kept first.": 'Remplace tous les Mii de la NAND émulée par ceux de la Wii. Une copie est gardée avant.',
    "Takes this Mii out of the emulated NAND. The Wii's own Miis are not changed.": 'Retire ce Mii de la NAND émulée. Les Mii de la Wii ne changent pas.',
    'The Mii could not be changed. See session.log for the reason.': "Le Mii n'a pas pu être modifié. Voir session.log pour la raison.",
    'The Miis could not be read. See session.log for the reason.': "Les Mii n'ont pas pu être lus. Voir session.log pour la raison.",
    'The Wii has no Miis.': "La Wii n'a aucun Mii.",
    "The Wii's Miis and this emulated NAND's side by side: copy one or all of them either way.": "Les Mii de la Wii et ceux de cette NAND émulée côte à côte : copiez-en un ou tous, dans un sens ou dans l'autre.",
    'The emulated NAND has no Miis yet.': "La NAND émulée n'a pas encore de Mii.",
    "This writes {1} into the Wii's own memory. A backup of the Wii's Miis is kept in the emulated NAND folder first. Keep the Wii turned on until it finishes.": "Ceci écrit {1} dans la mémoire de la Wii. Une copie des Mii de la Wii est d'abord gardée dans le dossier de la NAND émulée. Laissez la Wii allumée jusqu'à la fin.",
    '{1} is taken out of the emulated NAND. A backup of its Miis is kept first.': '{1} est retiré de la NAND émulée. Une copie de ses Mii est gardée avant.',
})



# Home's Layout button: its chooser also sets Home's order.
T.update({
    'Layout and order': ('Diseño y orden', 'レイアウトと並び順', 'Layout e ordem', 'Layout e ordine'),
    'Home order: {1}': ('Orden de Inicio: {1}', 'ホームの並び順：{1}', 'Ordem do Início: {1}', 'Ordine della Home: {1}'),
})
KO.update({
    'Layout and order': '레이아웃과 순서',
    'Home order: {1}': '홈 정렬 순서: {1}',
})
FR.update({
    'Layout and order': 'Disposition et ordre',
    'Home order: {1}': "Ordre de l'accueil : {1}",
})

# CTGP-R updates (review of #561): a card that can't say whether the update
# is there, a failed check after an update went in, and an update file the
# card would not remove.
T.update({
    "The update file update.dif in the ctgpr folder on the SD card could not be removed. Delete it on a computer.": ('No se pudo borrar el archivo de actualización update.dif de la carpeta ctgpr de la tarjeta SD. Bórralo con un ordenador.', 'SDカードのctgprフォルダにある更新ファイルupdate.difを削除できませんでした。パソコンで削除してください。', 'Não foi possível apagar o ficheiro de atualização update.dif da pasta ctgpr do cartão SD. Apague-o num computador.', "Non è stato possibile eliminare il file di aggiornamento update.dif dalla cartella ctgpr della scheda SD. Eliminalo da un computer."),
    'the SD card could not be read; try again': ('no se pudo leer la tarjeta SD; inténtalo de nuevo', 'SDカードを読み込めませんでした。もう一度お試しください', 'não foi possível ler o cartão SD; tente novamente', 'non è stato possibile leggere la scheda SD; riprova'),
    'the update server could not be asked for the next one ({1})': ('no se pudo consultar al servidor de actualizaciones por la siguiente ({1})', '次の更新について更新サーバーに問い合わせできませんでした（{1}）', 'não foi possível perguntar ao servidor de atualizações pela seguinte ({1})', 'non è stato possibile chiedere al server degli aggiornamenti il successivo ({1})'),
})
KO.update({
    "The update file update.dif in the ctgpr folder on the SD card could not be removed. Delete it on a computer.": 'SD 카드의 ctgpr 폴더에 있는 업데이트 파일 update.dif를 삭제할 수 없었습니다. 컴퓨터에서 삭제하세요.',
    'the SD card could not be read; try again': 'SD 카드를 읽을 수 없었습니다. 다시 시도하세요',
    'the update server could not be asked for the next one ({1})': '다음 업데이트를 업데이트 서버에 요청할 수 없었습니다 ({1})',
})
FR.update({
    "The update file update.dif in the ctgpr folder on the SD card could not be removed. Delete it on a computer.": "Le fichier de mise à jour update.dif du dossier ctgpr de la carte SD n'a pas pu être supprimé. Supprimez-le depuis un ordinateur.",
    'the SD card could not be read; try again': "la carte SD n'a pas pu être lue ; réessayez",
    'the update server could not be asked for the next one ({1})': "le serveur de mises à jour n'a pas pu être interrogé pour la suivante ({1})",
})


# CTGP-R updates (review of #561): a held update the card would not rename
# back.
T.update({
    'A waiting CTGP-R update could not be put back. Rename update.dif.held in the ctgpr folder on the SD card to update.dif, and it installs next time.': ('No se pudo devolver una actualización de CTGP-R en espera. Cambia el nombre de update.dif.held a update.dif en la carpeta ctgpr de la tarjeta SD y se instalará la próxima vez.', '待機中のCTGP-Rの更新を元に戻せませんでした。SDカードのctgprフォルダにあるupdate.dif.heldの名前をupdate.difに変更すると、次回インストールされます。', 'Não foi possível repor uma atualização do CTGP-R em espera. Mude o nome de update.dif.held para update.dif na pasta ctgpr do cartão SD e ela será instalada da próxima vez.', "Non è stato possibile ripristinare un aggiornamento di CTGP-R in attesa. Rinomina update.dif.held in update.dif nella cartella ctgpr della scheda SD e verrà installato la prossima volta."),
})
KO.update({
    'A waiting CTGP-R update could not be put back. Rename update.dif.held in the ctgpr folder on the SD card to update.dif, and it installs next time.': '대기 중인 CTGP-R 업데이트를 되돌릴 수 없었습니다. SD 카드의 ctgpr 폴더에서 update.dif.held의 이름을 update.dif로 바꾸면 다음에 설치됩니다.',
})
FR.update({
    'A waiting CTGP-R update could not be put back. Rename update.dif.held in the ctgpr folder on the SD card to update.dif, and it installs next time.': "Une mise à jour de CTGP-R en attente n'a pas pu être remise en place. Renommez update.dif.held en update.dif dans le dossier ctgpr de la carte SD, et elle s'installera la prochaine fois.",
})

# Play time on the game page (#642).
T.update({
    'Play time {1}': ('Tiempo de juego {1}', 'プレイ時間 {1}', 'Tempo de jogo {1}', 'Tempo di gioco {1}'),
    'Play time not recorded': ('Tiempo de juego sin registrar', 'プレイ時間は記録されません', 'Tempo de jogo não registrado', 'Tempo di gioco non registrato'),
    '{1} h {2} min': ('{1} h {2} min', '{1}時間{2}分', '{1} h {2} min', '{1} h {2} min'),
    '{1} min': ('{1} min', '{1}分', '{1} min', '{1} min'),
    'under 1 min': ('menos de 1 min', '1分未満', 'menos de 1 min', 'meno di 1 min'),
})
KO.update({
    'Play time {1}': '플레이 시간 {1}',
    'Play time not recorded': '플레이 시간이 기록되지 않음',
    '{1} h {2} min': '{1}시간 {2}분',
    '{1} min': '{1}분',
    'under 1 min': '1분 미만',
})
FR.update({
    'Play time {1}': 'Temps de jeu {1}',
    'Play time not recorded': 'Temps de jeu non enregistré',
    '{1} h {2} min': '{1} h {2} min',
    '{1} min': '{1} min',
    'under 1 min': 'moins de 1 min',
})

# A GameCube launch without its SD memory card.
T.update({
    "A game couldn't use its memory card": (
        "Un juego no pudo usar su tarjeta de memoria", "メモリーカードを使えなかったゲームがあります",
        "Um jogo não pôde usar seu cartão de memória", "Un gioco non ha potuto usare la sua Memory Card"),
    "Last time you played {1}, RiftWii couldn't connect its memory card, so the game couldn't load or save. Your saves on the card are safe. Please send a problem report (Settings > Help) so it can be fixed.": (
        "La última vez que jugaste a {1}, RiftWii no pudo conectar su tarjeta de memoria y el juego no pudo cargar ni guardar. Tus partidas siguen a salvo. Envía un informe desde Ajustes > Ayuda para que podamos corregirlo.",
        "前回{1}で遊んだとき、RiftWiiはメモリーカードを接続できず、ゲームはセーブを読み込むことも保存することもできませんでした。カードのセーブは残っています。修正のため、設定 > ヘルプから問題を報告してください。",
        "Na última vez que você jogou {1}, o RiftWii não conseguiu conectar o cartão de memória. O jogo não pôde carregar nem salvar. Seus saves estão seguros. Envie um relatório em Configurações > Ajuda para que possamos corrigir o problema.",
        "L'ultima volta che hai giocato a {1}, RiftWii non ha potuto collegare la Memory Card e il gioco non ha potuto caricare o salvare. I tuoi salvataggi sono al sicuro. Invia una segnalazione da Impostazioni > Aiuto per aiutarci a risolvere il problema."),
    "This game can't use its memory card yet": (
        "Este juego aún no puede usar su tarjeta de memoria", "このゲームはまだメモリーカードを使えません",
        "Este jogo ainda não pode usar seu cartão de memória", "Questo gioco non può ancora usare la sua Memory Card"),
    "Last time, RiftWii couldn't connect the memory card to {1}, so it couldn't save. Your saves are safe.": (
        "La última vez, RiftWii no pudo conectar la tarjeta de memoria a {1} y el juego no pudo guardar. Tus partidas están a salvo.",
        "前回、RiftWiiは{1}にメモリーカードを接続できず、ゲームは保存できませんでした。セーブは残っています。",
        "Da última vez, o RiftWii não conseguiu conectar o cartão de memória a {1} e o jogo não pôde salvar. Seus saves estão seguros.",
        "L'ultima volta RiftWii non ha potuto collegare la Memory Card a {1} e il gioco non ha potuto salvare. I tuoi salvataggi sono al sicuro."),
    "The last time you played with an SD memory card, RiftWii couldn't connect it. Your saves are safe. Please send a problem report.": (
        "La última vez que jugaste con una tarjeta de memoria en la SD, RiftWii no pudo conectarla. Tus partidas están a salvo. Envía un informe del problema.",
        "前回SDカード上のメモリーカードで遊んだとき、RiftWiiはカードを接続できませんでした。セーブは残っています。問題を報告してください。",
        "Na última vez que você jogou com um cartão de memória no SD, o RiftWii não conseguiu conectá-lo. Seus saves estão seguros. Envie um relatório do problema.",
        "L'ultima volta che hai giocato con una Memory Card sulla scheda SD, RiftWii non è riuscito a collegarla. I tuoi salvataggi sono al sicuro. Invia una segnalazione."),
})
KO.update({
    "A game couldn't use its memory card": "메모리 카드를 사용하지 못한 게임이 있습니다",
    "Last time you played {1}, RiftWii couldn't connect its memory card, so the game couldn't load or save. Your saves on the card are safe. Please send a problem report (Settings > Help) so it can be fixed.":
        "지난번 {1} 플레이 중 RiftWii가 메모리 카드를 연결하지 못해 불러오거나 저장할 수 없었습니다. 카드의 세이브는 그대로 있습니다. 문제를 해결할 수 있도록 설정 > 도움말에서 신고해 주세요.",
    "This game can't use its memory card yet": "이 게임은 아직 메모리 카드를 사용할 수 없습니다",
    "Last time, RiftWii couldn't connect the memory card to {1}, so it couldn't save. Your saves are safe.":
        "지난번 RiftWii가 {1}에 메모리 카드를 연결하지 못해 게임에서 저장할 수 없었습니다. 기존 세이브는 그대로 있습니다.",
    "The last time you played with an SD memory card, RiftWii couldn't connect it. Your saves are safe. Please send a problem report.":
        "지난번에 SD 카드의 메모리 카드로 플레이할 때 RiftWii가 카드를 연결하지 못했습니다. 세이브는 그대로 있습니다. 문제를 신고해 주세요.",
})
FR.update({
    "A game couldn't use its memory card": "Un jeu n’a pas pu utiliser sa carte mémoire",
    "Last time you played {1}, RiftWii couldn't connect its memory card, so the game couldn't load or save. Your saves on the card are safe. Please send a problem report (Settings > Help) so it can be fixed.":
        "Lors de votre dernière partie de {1}, RiftWii n’a pas pu connecter la carte mémoire. Le jeu n’a donc pas pu charger ni sauvegarder. Vos sauvegardes sont intactes. Signalez le problème dans Paramètres > Aide pour que nous puissions le corriger.",
    "This game can't use its memory card yet": "Ce jeu ne peut pas encore utiliser sa carte mémoire",
    "Last time, RiftWii couldn't connect the memory card to {1}, so it couldn't save. Your saves are safe.":
        "La dernière fois, RiftWii n’a pas pu connecter la carte mémoire à {1} et le jeu n’a pas pu sauvegarder. Vos sauvegardes sont intactes.",
    "The last time you played with an SD memory card, RiftWii couldn't connect it. Your saves are safe. Please send a problem report.":
        "Lors de votre dernière partie avec une carte mémoire sur SD, RiftWii n’a pas pu la connecter. Vos sauvegardes sont intactes. Signalez le problème.",
})


# Settings > Drives > Pack folder (#512).
T.update({
    'Pack folder': (
        'Carpeta de packs', 'パックのフォルダ',
        'Pasta de packs', 'Cartella dei pacchetti'),
    'Use default folders': (
        'Usar carpetas predeterminadas', '標準のフォルダを使う',
        'Usar pastas padrão', 'Usa cartelle predefinite'),
    'Where to look for Riivolution XML files first.': (
        'Dónde buscar primero los XML de Riivolution.', 'RiivolutionのXMLファイルを最初に探す場所です。',
        'Onde procurar primeiro os XML de Riivolution.', 'Dove cercare prima i file XML di Riivolution.'),
    'Choose one more folder on SD or USB to read packs from, after the usual folders. Choices and saves stay on SD.': (
        'Elige una carpeta más en SD o USB para leer packs, después de las carpetas habituales. Las opciones y partidas siguen en SD.', '通常のフォルダの後にパックを読むSDかUSBのフォルダを選びます。選択とセーブはSDに残ります。',
        'Escolha mais uma pasta no SD ou USB para ler packs, depois das pastas normais. Opções e saves ficam no SD.', "Scegli un'altra cartella su SD o USB da cui leggere i pacchetti, dopo quelle abituali. Scelte e salvataggi restano su SD."),
    'Open the folder that holds your Riivolution XML files, then pick Use this folder.': (
        'Abre la carpeta con tus XML de Riivolution y elige Usar esta carpeta.', 'RiivolutionのXMLファイルがあるフォルダを開き、このフォルダを使うを選びます。',
        'Abra a pasta com seus XML de Riivolution e escolha Usar esta pasta.', 'Apri la cartella dei file XML di Riivolution, poi scegli Usa questa cartella.'),
    'Packs are read again when you leave Settings.': (
        'Los packs se vuelven a leer al salir de Ajustes.', '設定を閉じるとパックを読み直します。',
        'Os packs são lidos novamente ao sair das configurações.', 'I pacchetti vengono riletti quando esci dalle impostazioni.'),
    'No mod packs found. Choose a pack folder in Settings > Drives.': (
        'No se encontraron packs. Elige una carpeta de packs en Ajustes > Unidades.', 'パックが見つかりません。設定 > ドライブでパックのフォルダを選んでください。',
        'Nenhum pack encontrado. Escolha uma pasta de packs em Configurações > Unidades.', 'Nessun pacchetto trovato. Scegli una cartella in Impostazioni > Unità.'),
    'No game here has mod packs yet. Press 1 for all games.': (
        'Ningún juego tiene packs todavía. Pulsa 1 para ver todos.', 'パックのあるゲームはまだありません。1ですべてのゲームを表示します。',
        'Nenhum jogo tem packs ainda. Aperte 1 para ver todos.', 'Nessun gioco ha ancora pacchetti. Premi 1 per vederli tutti.'),
    'Choose a pack folder in Settings > Drives.': (
        'Elige una carpeta de packs en Ajustes > Unidades.', '設定 > ドライブでパックのフォルダを選んでください。',
        'Escolha uma pasta de packs em Configurações > Unidades.', 'Scegli una cartella di pacchetti in Impostazioni > Unità.'),
})
KO.update({
    'Pack folder': '팩 폴더',
    'Use default folders': '기본 폴더 사용',
    'Where to look for Riivolution XML files first.': 'Riivolution XML 파일을 먼저 찾을 위치입니다.',
    'Choose one more folder on SD or USB to read packs from, after the usual folders. Choices and saves stay on SD.': '기존 폴더 다음에 팩을 읽을 SD 또는 USB 폴더를 하나 더 고르세요. 선택 사항과 세이브는 SD에 남습니다.',
    'Open the folder that holds your Riivolution XML files, then pick Use this folder.': 'Riivolution XML 파일이 있는 폴더를 열고 이 폴더 사용을 고르세요.',
    'Packs are read again when you leave Settings.': '설정을 나가면 팩을 다시 읽습니다.',
    'No mod packs found. Choose a pack folder in Settings > Drives.': '모드 팩을 찾지 못했습니다. 설정 > 드라이브에서 팩 폴더를 고르세요.',
    'No game here has mod packs yet. Press 1 for all games.': '아직 모드 팩이 있는 게임이 없습니다. 1로 모든 게임을 보세요.',
    'Choose a pack folder in Settings > Drives.': '설정 > 드라이브에서 팩 폴더를 고르세요.',
})
FR.update({
    'Pack folder': 'Dossier des packs',
    'Use default folders': 'Utiliser les dossiers par défaut',
    'Where to look for Riivolution XML files first.': 'Où chercher les fichiers XML Riivolution en premier.',
    'Choose one more folder on SD or USB to read packs from, after the usual folders. Choices and saves stay on SD.': 'Choisissez un dossier de plus sur SD ou USB où lire les packs, après les dossiers habituels. Choix et sauvegardes restent sur SD.',
    'Open the folder that holds your Riivolution XML files, then pick Use this folder.': 'Ouvrez le dossier contenant vos fichiers XML Riivolution, puis choisissez Utiliser ce dossier.',
    'Packs are read again when you leave Settings.': 'Les packs sont relus quand vous quittez les paramètres.',
    'No mod packs found. Choose a pack folder in Settings > Drives.': 'Aucun pack trouvé. Choisissez un dossier dans Paramètres > Lecteurs.',
    'No game here has mod packs yet. Press 1 for all games.': 'Aucun jeu ici n’a encore de packs. Appuyez sur 1 pour tous les jeux.',
    'Choose a pack folder in Settings > Drives.': 'Choisissez un dossier de packs dans Paramètres > Lecteurs.',
})


T.update({
    "That folder's name cannot be saved. Choose a shorter, plain folder name.": (
        "No se puede guardar ese nombre. Elige un nombre de carpeta más corto y sencillo.",
        "そのフォルダ名は保存できません。短く簡単な名前のフォルダを選んでください。",
        "Esse nome não pode ser salvo. Escolha um nome de pasta mais curto e simples.",
        "Il nome non può essere salvato. Scegli un nome di cartella più breve e semplice."),
})
KO.update({
    "That folder's name cannot be saved. Choose a shorter, plain folder name.": "폴더 이름을 저장할 수 없습니다. 더 짧고 간단한 이름을 고르세요.",
})
FR.update({
    "That folder's name cannot be saved. Choose a shorter, plain folder name.": "Ce nom ne peut pas être enregistré. Choisissez un nom de dossier plus court et simple.",
})

# Plain wording for Settings and the game page.
T.update({
    "Choose where Wii games save unless a game uses its own setting.": (
        "Elige dónde guardan los juegos de Wii si no tienen su propio ajuste.",
        "ゲーム別に選んでいないときのWiiのセーブ先を選べます。",
        "Escolha onde os jogos de Wii salvam se não tiverem seu próprio ajuste.",
        "Scegli dove salvano i giochi Wii se non hanno un’impostazione propria."),
    "Choose which drive holds the Wii copy, or use USB Loader GX's copy.": (
        "Elige dónde guardar la copia de Wii o usa la de USB Loader GX.",
        "Wiiのコピーを置くドライブを選ぶか、USB Loader GXのコピーを使います。",
        "Escolha a unidade da cópia do Wii ou use a cópia do USB Loader GX.",
        "Scegli l’unità della copia della Wii o usa quella di USB Loader GX."),
    "Keep just saves, or use Wii settings and Miis too if you have a full copy.": (
        "Conserva solo partidas o usa también los ajustes y Miis si tienes una copia completa.",
        "セーブだけを使うか、Wiiの全部のコピーがあれば設定やMiiも使えます。",
        "Guarde só os saves ou use também ajustes e Miis se tiver uma cópia completa.",
        "Tieni solo i salvataggi o usa anche impostazioni e Mii se hai una copia completa."),
    "Leave the adapter off.": (
        "Deja el adaptador desactivado.",
        "アダプターをオフにします。",
        "Deixe o adaptador desligado.",
        "Lascia l’adattatore spento."),
    "This can freeze a Wii U when starting a game from SD or USB. Use Automatic for normal play.": (
        "Esto puede colgar la Wii U al iniciar un juego desde SD o USB. Usa Automático para jugar normalmente.",
        "SDやUSBのゲームを始めるときにWii Uが止まることがあります。ふだんは「自動」を使ってください。",
        "Isso pode travar a Wii U ao iniciar um jogo por SD ou USB. Use Automático para jogar normalmente.",
        "Può bloccare la Wii U all’avvio di un gioco da SD o USB. Di solito usa Automatico."),
    "Lets you plug in the adapter after a game starts. Requires IOS 58 or d2x cIOS.": (
        "Permite conectar el adaptador tras iniciar el juego. Requiere IOS 58 o cIOS d2x.",
        "ゲーム開始後にアダプターをつなげます。IOS 58かd2x cIOSが必要です。",
        "Permite conectar o adaptador depois que o jogo começa. Precisa de IOS 58 ou cIOS d2x.",
        "Permette di collegare l’adattatore a gioco avviato. Serve IOS 58 o d2x cIOS."),
    "Plug in the adapter before play to use GameCube controllers in free ports. Requires IOS 58 or d2x cIOS.": (
        "Conecta el adaptador antes de jugar para usar mandos de GameCube en puertos libres. Requiere IOS 58 o cIOS d2x.",
        "ゲームの前につなぐと、空いているポートでGCコントローラーを使えます。IOS 58かd2x cIOSが必要です。",
        "Conecte o adaptador antes de jogar para usar controles de GameCube nas portas livres. Precisa de IOS 58 ou cIOS d2x.",
        "Collega l’adattatore prima di giocare per usare i controller GameCube nelle porte libere. Serve IOS 58 o d2x cIOS."),
    "To see your RiiTag, set riitag_id to your Discord user ID in sd:/riftwii/settings.txt.": (
        "Para ver tu RiiTag, pon tu ID de usuario de Discord en riitag_id en sd:/riftwii/settings.txt.",
        "RiiTagを見るには、sd:/riftwii/settings.txtのriitag_idにDiscordのユーザーIDを入れてください。",
        "Para ver seu RiiTag, coloque seu ID de usuário do Discord em riitag_id no arquivo sd:/riftwii/settings.txt.",
        "Per vedere il tuo RiiTag, imposta riitag_id con il tuo ID utente Discord in sd:/riftwii/settings.txt."),
    "See the game you last played on your RiiTag.": (
        "Mira en tu RiiTag el último juego que jugaste.",
        "RiiTagで最後に遊んだゲームを見られます。",
        "Veja no RiiTag o último jogo que você jogou.",
        "Vedi l’ultimo gioco che hai avviato sul tuo RiiTag."),
    "Your Wii U may freeze": (
        "Tu Wii U se puede colgar",
        "Wii Uが止まることがあります",
        "Sua Wii U pode travar",
        "La Wii U può bloccarsi"),
    "The adapter can freeze your Wii U when you start a game from SD or USB. If it freezes, hold the power button to turn the console off.": (
        "El adaptador puede colgar la Wii U al iniciar un juego desde SD o USB. Si se cuelga, mantén pulsado el botón de encendido para apagarla.",
        "SDやUSBのゲームを始めるときに、アダプターでWii Uが止まることがあります。止まったら電源ボタンを長押しして切ってください。",
        "O adaptador pode travar a Wii U ao iniciar um jogo por SD ou USB. Se travar, segure o botão liga/desliga para desligar o console.",
        "L’adattatore può bloccare la Wii U all’avvio di un gioco da SD o USB. Se si blocca, tieni premuto il pulsante di accensione per spegnerla."),
    "Turn on anyway": (
        "Activar igual",
        "それでもオン",
        "Ligar mesmo assim",
        "Attiva comunque"),
    "Turn this on only to test the adapter. You can switch back to Automatic here at any time.": (
        "Actívalo solo para probar el adaptador. Puedes volver a Automático aquí cuando quieras.",
        "アダプターを試すときだけオンにしてください。いつでもここで「自動」に戻せます。",
        "Ligue só para testar o adaptador. Você pode voltar para Automático aqui quando quiser.",
        "Attivalo solo per provare l’adattatore. Puoi tornare ad Automatico qui in qualsiasi momento."),
    "Keep current": (
        "No cambiar",
        "変えない",
        "Não mudar",
        "Non cambiare"),
    "RiftWii will reset and restart. Your per-game settings, favorites, play history, mods and parental controls stay as they are.": (
        "RiftWii restablecerá sus ajustes y se reiniciará. Los ajustes de cada juego, los favoritos, el historial, los mods y el control parental no cambian.",
        "設定を元に戻してRiftWiiを開き直します。ゲーム別の設定、お気に入り、遊んだ記録、MOD、保護者による制限は変わりません。",
        "O RiftWii vai voltar aos ajustes padrão e reiniciar. Os ajustes de cada jogo, favoritos, histórico, mods e controle parental não mudam.",
        "RiftWii ripristina le impostazioni e si riavvia. Impostazioni dei singoli giochi, preferiti, cronologia, mod e filtro famiglia non cambiano."),
    "Default settings restored.": (
        "Se restauraron los ajustes iniciales.",
        "設定を元に戻しました。",
        "Ajustes padrão restaurados.",
        "Impostazioni predefinite ripristinate."),
    "Show games from the SD card on Home.": (
        "Muestra los juegos de la SD en Inicio.",
        "SDカードのゲームをホームに表示します。",
        "Mostra os jogos do SD na tela inicial.",
        "Mostra i giochi della scheda SD nella Home."),
    "Checking for updates...": (
        "Buscando actualizaciones...",
        "更新を確認しています...",
        "Buscando atualizações...",
        "Ricerca di aggiornamenti..."),
    "RiftWii will close while you add, update or remove its Wii Menu channel. It opens again when you're done.": (
        "RiftWii se cerrará mientras añades, actualizas o quitas su canal de Wii. Volverá a abrirse cuando termines.",
        "Wiiメニューのチャンネルを追加、更新、削除する間はRiftWiiが閉じます。終わるとまた開きます。",
        "O RiftWii fecha enquanto você adiciona, atualiza ou remove o canal do Menu Wii. Ele abre de novo quando você terminar.",
        "RiftWii si chiude mentre aggiungi, aggiorni o rimuovi il canale del menu Wii. Si riapre quando hai finito."),
    "Show only GameCube games from USB because SD game search is off.": (
        "Muestra solo juegos de GameCube del USB porque la búsqueda en SD está desactivada.",
        "SDのゲーム検索がオフなので、USBのゲームキューブ作品だけを表示します。",
        "Mostra só jogos de GameCube do USB porque a busca no SD está desligada.",
        "Mostra solo i giochi GameCube su USB perché la ricerca su SD è spenta."),
    "Show only GameCube games from SD and USB.": (
        "Muestra solo juegos de GameCube de SD y USB.",
        "SDとUSBのゲームキューブ作品だけを表示します。",
        "Mostra só jogos de GameCube do SD e USB.",
        "Mostra solo i giochi GameCube su SD e USB."),
    "Show all your games, or only the ones on one drive or on the Wii itself.": (
        "Muestra todos tus juegos, o solo los de una unidad o los de la propia Wii.",
        "すべてのゲームか、1つのドライブやWii本体のゲームだけを表示します。",
        "Mostra todos os seus jogos, ou só os de uma unidade ou do próprio Wii.",
        "Mostra tutti i tuoi giochi, o solo quelli di un'unità o della Wii stessa."),
    "Show the front cover of each game.": (
        "Muestra la carátula de cada juego.",
        "ゲームごとにカバーの表を表示します。",
        "Mostra a capa de cada jogo.",
        "Mostra la copertina di ogni gioco."),
    "Show 3D game boxes on a turning wheel.": (
        "Muestra las cajas 3D de los juegos sobre una rueda que gira.",
        "ゲームの3Dケースを回る輪の上に並べます。",
        "Mostra as caixas 3D dos jogos sobre uma roda que gira.",
        "Mostra le confezioni 3D dei giochi su una ruota che gira."),
    "Fan out the game boxes.": (
        "Coloca las cajas de los juegos en abanico.",
        "ゲームの箱を広げて並べます。",
        "Espalha as caixas dos jogos em leque.",
        "Mostra le confezioni dei giochi a ventaglio."),
    "Line up the game boxes on a shelf.": (
        "Coloca las cajas de los juegos en un estante.",
        "ゲームの箱を棚に並べます。",
        "Coloca as caixas dos jogos em uma prateleira.",
        "Allinea le confezioni dei giochi su uno scaffale."),
    "Show moving game icons like the Wii Menu.": (
        "Muestra iconos animados como en el menú de Wii.",
        "Wiiメニューのように動くアイコンを並べます。",
        "Mostra ícones animados como no Menu Wii.",
        "Mostra icone animate come nel menu Wii."),
    "List games by name without pictures.": (
        "Muestra los nombres de los juegos sin imágenes.",
        "画像なしでゲーム名を表示します。",
        "Lista os nomes dos jogos sem imagens.",
        "Elenca i nomi dei giochi senza immagini."),
    "This game uses the card in slot B as slot A, not the SD card.": (
        "Este juego usa la tarjeta de la ranura B como ranura A, no la SD.",
        "このゲームはSDではなく、スロットBのカードをAとして使います。",
        "Este jogo usa o cartão do slot B como se estivesse no A, não o SD.",
        "Il gioco usa la memory card nello slot B come slot A, non la scheda SD."),
    "This game saves to the card in slot A, not the SD card.": (
        "Este juego guarda en la tarjeta de la ranura A, no en la SD.",
        "このゲームはSDではなく、スロットAのカードにセーブします。",
        "Este jogo salva no cartão do slot A, não no SD.",
        "Il gioco salva sulla memory card nello slot A, non sulla scheda SD."),
    "The card is full. Make room on the Memory Card page or use a different card to save.": (
        "La tarjeta está llena. Haz espacio en Tarjeta de memoria o usa otra tarjeta para guardar.",
        "カードがいっぱいです。メモリーカードのページで空きを作るか、別のカードにセーブしてください。",
        "O cartão está cheio. Libere espaço na página do cartão ou use outro cartão para salvar.",
        "La memory card è piena. Libera spazio nella sua pagina o usane un’altra per salvare."),
    "The card is full. Free up space on the Memory Card page before you play.": (
        "La tarjeta está llena. Haz espacio en Tarjeta de memoria antes de jugar.",
        "カードがいっぱいです。遊ぶ前にメモリーカードのページで空きを作ってください。",
        "O cartão está cheio. Libere espaço na página do cartão antes de jogar.",
        "La memory card è piena. Libera spazio nella sua pagina prima di giocare."),
    "CTGP Revolution only plays offline here.": (
        "Aquí CTGP Revolution solo se juega sin conexión.",
        "ここではCTGP Revolutionをオフラインでだけ遊べます。",
        "Aqui, o CTGP Revolution só roda offline.",
        "Qui CTGP Revolution si gioca solo offline."),
    "CTGP Revolution starts from its own channel.": (
        "CTGP Revolution se inicia desde su propio canal.",
        "CTGP Revolutionは専用チャンネルから起動します。",
        "O CTGP Revolution abre pelo próprio canal.",
        "CTGP Revolution si avvia dal suo canale."),
    "Choose four digits that are hard to guess.": (
        "Elige cuatro números difíciles de adivinar.",
        "当てにくい4けたの番号を選んでください。",
        "Escolha quatro dígitos difíceis de adivinhar.",
        "Scegli quattro cifre difficili da indovinare."),
    "Enter the same four digits.": (
        "Escribe los mismos cuatro números.",
        "同じ4けたの番号を入れてください。",
        "Digite os mesmos quatro dígitos.",
        "Inserisci le stesse quattro cifre."),
    "The two PINs didn't match.": (
        "Los dos PIN no coinciden.",
        "2回の暗証番号が一致しませんでした。",
        "Os dois PINs não são iguais.",
        "I due PIN non coincidono."),
    "Change the four-digit PIN.": (
        "Cambia el PIN de cuatro números.",
        "4けたの暗証番号を変えます。",
        "Mude o PIN de quatro dígitos.",
        "Cambia il PIN di quattro cifre."),
    "Set a four-digit PIN to turn on parental controls.": (
        "Pon un PIN de cuatro números para activar el control parental.",
        "4けたの暗証番号を決めて、保護者による制限をオンにします。",
        "Defina um PIN de quatro dígitos para ligar o controle parental.",
        "Imposta un PIN di quattro cifre per attivare il filtro famiglia."),
    "Locked games need the PIN to start. Hidden games also disappear from Home.": (
        "Los juegos bloqueados necesitan el PIN. Los ocultos tampoco se ven en Inicio.",
        "制限したゲームには暗証番号が必要です。隠すとホームにも出なくなります。",
        "Jogos bloqueados pedem o PIN. Os escondidos também somem da tela inicial.",
        "I giochi bloccati chiedono il PIN. Quelli nascosti spariscono anche dalla Home."),
    "Games rated above this age need the PIN.": (
        "Los juegos para mayores de esta edad necesitan el PIN.",
        "この年齢をこえるゲームには暗証番号が必要です。",
        "Jogos com classificação acima desta idade pedem o PIN.",
        "I giochi con un’età consigliata più alta chiedono il PIN."),
    "Choose whether games with no age rating need the PIN.": (
        "Elige si los juegos sin clasificación por edad necesitan el PIN.",
        "対象年齢が分からないゲームに暗証番号が必要かを選べます。",
        "Escolha se jogos sem faixa etária pedem o PIN.",
        "Scegli se i giochi senza classificazione chiedono il PIN."),
    "Hide extra HOME Menu buttons or make them ask for the PIN.": (
        "Oculta los botones extra de HOME o haz que pidan el PIN.",
        "HOMEメニューの追加ボタンを隠すか、暗証番号で保護します。",
        "Esconda os botões extras do menu HOME ou faça-os pedir o PIN.",
        "Nascondi i pulsanti extra del menu HOME o fai chiedere il PIN."),
    "Choose whether opening Settings from Home needs the PIN. This page always needs it.": (
        "Elige si abrir Ajustes desde Inicio requiere el PIN. Esta página siempre lo pide.",
        "ホームから設定を開くときに暗証番号が必要かを選べます。このページでは常に必要です。",
        "Escolha se abrir Configurações na tela inicial pede o PIN. Esta página sempre pede.",
        "Scegli se aprire Impostazioni dalla Home richiede il PIN. Questa pagina lo chiede sempre."),
    "Remove the PIN and unlock all games.": (
        "Quita el PIN y desbloquea todos los juegos.",
        "暗証番号を消し、すべてのゲームの制限を解除します。",
        "Remova o PIN e desbloqueie todos os jogos.",
        "Togli il PIN e sblocca tutti i giochi."),
    "Games above your age limit need this PIN. If you forget it, remove parental_pin from sd:/riftwii/settings.txt.": (
        "Los juegos para mayores de la edad elegida piden este PIN. Si lo olvidas, borra parental_pin de sd:/riftwii/settings.txt.",
        "選んだ年齢をこえるゲームには暗証番号が必要です。忘れたらsd:/riftwii/settings.txtのparental_pinを消してください。",
        "Jogos acima da idade escolhida pedem este PIN. Se esquecer, remova parental_pin de sd:/riftwii/settings.txt.",
        "I giochi sopra il limite scelto chiedono questo PIN. Se lo dimentichi, togli parental_pin da sd:/riftwii/settings.txt."),
    "Return to the Wii Menu or turn off the console.": (
        "Vuelve al menú de Wii o apaga la consola.",
        "Wiiメニューに戻るか、電源を切ります。",
        "Volte ao Menu Wii ou desligue o console.",
        "Torna al menu Wii o spegni la console."),
    "Go to the Homebrew Channel or the Wii Menu, restart, or turn off the console.": (
        "Ve al Canal Homebrew o al Menú de Wii, reinicia o apaga la consola.",
        "Homebrew Channel か Wiiメニューに行くか、再起動するか、電源を切ります。",
        "Vá para o Canal Homebrew ou o Menu Wii, reinicie ou desligue o console.",
        "Vai al Canale Homebrew o al Menu Wii, riavvia o spegni la console."),
    "Go to the Homebrew Channel, the Wii Menu or Priiloader, or turn off the console.": (
        "Ve al Canal Homebrew, al Menú de Wii o a Priiloader, o apaga la consola.",
        "Homebrew Channel、Wiiメニュー、Priiloader に行くか、電源を切ります。",
        "Vá para o Canal Homebrew, o Menu Wii ou o Priiloader, ou desligue o console.",
        "Vai al Canale Homebrew, al Menu Wii o a Priiloader, o spegni la console."),
    "Show more settings. You can find them in Search even when this is off.": (
        "Muestra más ajustes. Puedes encontrarlos con la búsqueda aunque esté desactivado.",
        "設定をさらに表示します。オフでも検索で見つかります。",
        "Mostra mais ajustes. Você pode achá-los na busca mesmo com a opção desligada.",
        "Mostra altre impostazioni. Puoi trovarle con la ricerca anche se è disattivato."),
    "RiftWii couldn't find d2x cIOS. Install it to play Wii games from SD or USB.": (
        "RiftWii no encontró cIOS d2x. Instálalo para jugar desde SD o USB.",
        "d2x cIOSが見つかりません。SDやUSBでWiiのゲームを遊ぶには入れてください。",
        "O RiftWii não encontrou o cIOS d2x. Instale-o para jogar jogos de Wii por SD ou USB.",
        "RiftWii non trova d2x cIOS. Installalo per giocare ai giochi Wii da SD o USB."),
    "Play with the mods and settings shown here.": (
        "Juega con los mods y ajustes que ves aquí.",
        "ここに表示されたMODと設定で遊びます。",
        "Jogue com os mods e ajustes desta tela.",
        "Gioca con le mod e le impostazioni di questa pagina."),
    "The first start makes a copy of {1}. After that, it starts right away.": (
        "El primer inicio crea una copia de {1}. Después arranca enseguida.",
        "初回に{1}のコピーを作ります。次からはすぐ始まります。",
        "Na primeira vez, faz uma cópia de {1}. Depois disso, inicia na hora.",
        "Al primo avvio crea una copia di {1}. Poi parte subito."),
    "Saves to your {1} memory card and backs it up before play.": (
        "Guarda en tu tarjeta de {1} y hace una copia antes de jugar.",
        "{1}のメモリーカードに保存し、遊ぶ前にそのコピーを作ります。",
        "Salva no cartão do {1} e faz uma cópia antes de jogar.",
        "Salva sulla memory card di {1} e ne fa una copia prima di giocare."),
    "Saves to the memory card named {1}.": (
        "Guarda en la tarjeta llamada {1}.",
        "{1}というメモリーカードに保存します。",
        "Salva no cartão chamado {1}.",
        "Salva sulla memory card chiamata {1}."),
    "Saves to the shared memory card.": (
        "Guarda en la tarjeta compartida.",
        "共用のメモリーカードに保存します。",
        "Salva no cartão compartilhado.",
        "Salva sulla memory card condivisa."),
    "Saves to this game's own memory card.": (
        "Guarda en la tarjeta de este juego.",
        "このゲーム専用のメモリーカードに保存します。",
        "Salva no cartão deste jogo.",
        "Salva sulla memory card di questo gioco."),
    "Remove the side bars, or try removing the top and bottom bars too.": (
        "Quita las franjas laterales o prueba a quitar también las de arriba y abajo.",
        "左右の黒い帯を消せます。上下の帯も消す設定を試せます。",
        "Tire as barras laterais ou tente tirar também as de cima e de baixo.",
        "Togli le bande laterali o prova a togliere anche quelle sopra e sotto."),
    "Try this if an imported US or Japanese game has no picture.": (
        "Prueba esto si no se ve un juego importado de EE. UU. o Japón.",
        "アメリカや日本からのゲームが映らないときに試してください。",
        "Tente isso se um jogo importado dos EUA ou do Japão ficar sem imagem.",
        "Prova se un gioco importato dagli Stati Uniti o dal Giappone non mostra l’immagine."),
    "Turn rumble off for this game only.": (
        "Desactiva la vibración solo para este juego.",
        "このゲームだけ振動をオフにできます。",
        "Desligue a vibração só neste jogo.",
        "Disattiva la vibrazione solo per questo gioco."),
    "Turn Wii Remote sound off for this game only.": (
        "Silencia el mando de Wii solo para este juego.",
        "このゲームだけWiiリモコンの音をオフにできます。",
        "Desligue o som do Wii Remote só neste jogo.",
        "Disattiva l’audio del telecomando Wii solo per questo gioco."),
    "Saves a record when the game crashes, for a problem report. Turn it off if the game's own crash screen stops working.": (
        "Guarda un registro si el juego falla, para informar del problema. Desactívalo si la pantalla de errores del propio juego deja de funcionar.",
        "ゲームが停止したときに問題報告用の記録を保存します。ゲームのエラー画面が動かなくなる場合はオフにしてください。",
        "Salva um registro quando o jogo trava, para relatar o problema. Desligue se a tela de erro do próprio jogo parar de funcionar.",
        "Salva un registro quando il gioco si blocca, per segnalare il problema. Disattiva se la schermata di errore del gioco smette di funzionare."),
    "Lets an imported game use the country names it expects.": (
        "Permite que un juego importado use los nombres de país que espera.",
        "海外のゲームがその地域の国名を使えるようにします。",
        "Deixa o jogo importado usar os nomes de país que ele espera.",
        "Fa usare a un gioco importato i nomi dei paesi che si aspetta."),
    "Downloads this game's cover.": (
        "Descarga la carátula de este juego.",
        "このゲームのカバーをダウンロードします。",
        "Baixa a capa deste jogo.",
        "Scarica la copertina di questo gioco."),
    "Use another cover if one is available. A cover you added takes priority.": (
        "Usa otra carátula si hay una. Si añadiste una tú, se muestra primero.",
        "別のカバーがあれば使えます。自分で入れたカバーが優先されます。",
        "Use outra capa se houver. Uma capa que você adicionou tem preferência.",
        "Usa un’altra copertina, se c’è. Una copertina aggiunta da te ha la precedenza."),
    "Pick a cover to keep offline. Back to automatic removes your choice.": (
        "Elige una carátula para usar sin internet. Volver a automático borra tu elección.",
        "オフラインでも使うカバーを選べます。自動に戻すと選んだカバーを消します。",
        "Escolha uma capa para usar offline. Voltar ao automático remove sua escolha.",
        "Scegli una copertina da tenere offline. Tornare ad Automatico rimuove la tua scelta."),
    "Choose which cover and game details to show.": (
        "Elige qué carátula y detalles mostrar.",
        "表示するカバーやゲーム情報を選べます。",
        "Escolha a capa e os detalhes do jogo que quer ver.",
        "Scegli quale copertina e quali dettagli mostrare."),
    "Use Fast unless the game needs the original speed. Original speed can freeze some games.": (
        "Usa Rápida salvo que el juego necesite la velocidad original. La original puede colgar algunos juegos.",
        "通常は「速い」を使ってください。元の速度では一部のゲームが止まることがあります。",
        "Use Rápido a menos que o jogo precise da velocidade original. Ela pode travar alguns jogos.",
        "Usa Veloce se il gioco non richiede la velocità originale. Con quella originale alcuni giochi possono bloccarsi."),
    "Lets a game use the real card in slot B as slot A (original Wii only).": (
        "Permite usar la tarjeta de la ranura B como si estuviera en A (solo en la Wii original).",
        "スロットBのカードをAとして使います（初期のWiiのみ）。",
        "Usa o cartão do slot B como se estivesse no A (só na Wii original).",
        "Usa la memory card nello slot B come slot A (solo sulla Wii originale)."),
    "Press A to choose or make a named card. Press Left for other kinds.": (
        "Pulsa A para elegir o crear una tarjeta con nombre. Pulsa Izquierda para ver otros tipos.",
        "Aで名前付きカードを選ぶか作ります。左で他の種類を選べます。",
        "Aperte A para escolher ou criar um cartão com nome. Aperte Esquerda para ver outros tipos.",
        "Premi A per scegliere o creare una memory card con nome. Premi Sinistra per gli altri tipi."),
    "480p and 240p are for US and Japanese games. This game keeps its own picture.": (
        "480p y 240p son para juegos de EE. UU. y Japón. Este juego mantiene su propia imagen.",
        "480pと240pは北米版と日本版のゲーム用です。このゲームは元の画面のままです。",
        "480p e 240p são para jogos dos EUA e do Japão. Este jogo mantém a própria imagem.",
        "480p e 240p sono per i giochi americani e giapponesi. Questo gioco mantiene la sua immagine."),
    "Try 240p for pixel art on an old tube TV. Some games keep their own picture mode.": (
        "Prueba 240p para ver juegos de píxeles en una tele de tubo. Algunos juegos conservan su modo de imagen.",
        "昔のテレビでドット絵を楽しむなら240pを試せます。一部のゲームは元の表示のままです。",
        "Experimente 240p para jogos de pixel em uma TV de tubo. Alguns jogos mantêm o modo de imagem original.",
        "Prova 240p per la pixel art su una TV a tubo catodico. Alcuni giochi mantengono la modalità originale."),
    "Default uses 480p if the Wii and cable are set up for it. Choose On (480p) to try it anyway.": (
        "El modo predeterminado usa 480p si la Wii y el cable lo permiten. Elige Activado (480p) para probarlo de todos modos.",
        "通常はWiiの設定とケーブルが対応していれば480pになります。「オン (480p)」で480pを試せます。",
        "O padrão usa 480p se a Wii e o cabo estiverem prontos. Escolha Ligado (480p) para tentar mesmo assim.",
        "Il valore predefinito usa 480p se Wii e cavo sono pronti. Scegli Sì (480p) per provarlo comunque."),
    "A sharper, steadier picture on a component cable, even in games without 480p.": (
        "Una imagen más nítida y estable con cable por componentes, incluso en juegos sin 480p.",
        "コンポーネントケーブルで、480pのないゲームでも画面がくっきり安定します。",
        "Uma imagem mais nítida e estável com cabo componente, mesmo em jogos sem 480p.",
        "Un'immagine più nitida e stabile con il cavo component, anche nei giochi senza 480p."),
    "Makes the game fill a widescreen TV, but menus and text still stretch.": (
        "Llena la pantalla ancha, pero los menús y textos siguen viéndose estirados.",
        "ゲーム画面はワイドになりますが、メニューや文字は横に伸びます。",
        "Preenche a tela larga, mas os menus e textos ainda ficam esticados.",
        "Riempie lo schermo panoramico, ma menu e testo restano allungati."),
    "Choose 60 Hz for smoother play if the game and TV support it.": (
        "Elige 60 Hz para jugar con más fluidez si el juego y la tele lo admiten.",
        "ゲームとテレビが対応していれば、60 Hzでなめらかに遊べます。",
        "Escolha 60 Hz para jogar com mais fluidez se o jogo e a TV aceitarem.",
        "Scegli 60 Hz per giocare in modo più fluido se gioco e TV lo supportano."),
    "Makes quiet games louder. At +6 dB, loud sounds may sound rough.": (
        "Sube el volumen de los juegos que suenan bajos. Con +6 dB, los sonidos fuertes pueden distorsionarse.",
        "音が小さいゲームの音量を上げます。+6 dBでは大きな音が割れることがあります。",
        "Aumenta o volume dos jogos baixos. Em +6 dB, sons altos podem ficar distorcidos.",
        "Alza il volume dei giochi poco rumorosi. A +6 dB, i suoni forti possono distorcersi."),
    "Change this game's language without changing the Wii's language.": (
        "Cambia el idioma de este juego sin cambiar el de la Wii.",
        "Wii本体の言語を変えずに、このゲームの言語を選べます。",
        "Mude o idioma deste jogo sem mudar o da Wii.",
        "Cambia la lingua di questo gioco senza cambiare quella della Wii."),
    "See which buttons to use to play or quit a GameCube game.": (
        "Mira qué botones usar para jugar o salir de un juego de GameCube.",
        "ゲームキューブのゲームを遊ぶボタンと、やめるボタンを確認できます。",
        "Veja os botões para jogar ou sair de um jogo de GameCube.",
        "Vedi quali pulsanti usare per giocare o uscire da un gioco GameCube."),
    "RiftWii uses memory for {1}.": (
        "RiftWii usa memoria para {1}.",
        "RiftWiiは次の機能にメモリを使います。{1}。",
        "O RiftWii usa memória para {1}.",
        "RiftWii usa memoria per {1}."),
    "If the game crashes or stays black, turn off extras you don't need and try again.": (
        "Si el juego se cierra o se queda en negro, desactiva lo que no necesites y vuelve a intentarlo.",
        "ゲームが止まったり画面が黒いままなら、使わない機能をオフにしてもう一度試してください。",
        "Se o jogo travar ou ficar em tela preta, desligue o que não precisa e tente de novo.",
        "Se il gioco si blocca o resta nero, disattiva ciò che non ti serve e riprova."),
    "Start like the Wii Menu to skip cheats and other RiftWii features.": (
        "Inicia como en el menú de Wii, sin trucos ni otras funciones de RiftWii.",
        "Wiiメニューと同じように起動し、チートなどのRiftWiiの機能を使いません。",
        "Inicie como no Menu Wii, sem trapaças nem outros recursos do RiftWii.",
        "Avvia come dal menu Wii, senza trucchi né altre funzioni di RiftWii."),
    "This game can't be played online.": (
        "Este juego no se puede jugar en línea.",
        "このゲームはオンラインで遊べません。",
        "Este jogo não tem modo online.",
        "Questo gioco non si può giocare online."),
    "Turn off the mod pack to choose your own online server.": (
        "Desactiva el pack de mods para elegir tu servidor.",
        "サーバーを選ぶにはMODパックをオフにしてください。",
        "Desligue o pacote de mods para escolher seu servidor.",
        "Disattiva il pacchetto mod per scegliere il server."),
    "Restore this game's default options without changing saves, cheats, mods or favorites.": (
        "Restaura las opciones iniciales sin cambiar partidas, trucos, mods ni favoritos.",
        "セーブやチート、MOD、お気に入りを変えずにゲームの設定を元に戻します。",
        "Restaure as opções padrão sem mudar saves, trapaças, mods ou favoritos.",
        "Ripristina le opzioni del gioco senza toccare salvataggi, trucchi, mod o preferiti."),
    "Show extra options. Any option you already changed stays visible.": (
        "Muestra más opciones. Las que ya cambiaste siguen a la vista.",
        "さらに設定を表示します。変更済みの設定はそのまま表示されます。",
        "Mostra mais opções. As que você já mudou continuam à vista.",
        "Mostra altre opzioni. Quelle che hai già cambiato restano visibili."),
    "Reset this game's options?": (
        "¿Restaurar las opciones del juego?",
        "このゲームの設定を元に戻しますか？",
        "Restaurar opções do jogo?",
        "Ripristinare le opzioni del gioco?"),
    "This game will use the default settings again. Your saves, save location, cheats, mods and favorite star stay as they are.": (
        "El juego volverá a los ajustes iniciales. Las partidas, su ubicación, los trucos, los mods y la estrella de favorito no cambian.",
        "ゲームの設定を元に戻します。セーブや保存先、チート、MOD、お気に入りは変わりません。",
        "O jogo volta a usar os ajustes padrão. Seus saves, onde você salva, trapaças, mods e favorito não mudam.",
        "Il gioco torna alle impostazioni predefinite. Salvataggi, posizione dei salvataggi, trucchi, mod e preferito non cambiano."),
    "See the game's story, release date and how many can play.": (
        "Mira la historia del juego, cuándo salió y cuántos pueden jugar.",
        "ゲームの内容や発売日、遊べる人数を見られます。",
        "Veja a história do jogo, quando saiu e quantos podem jogar.",
        "Scopri la storia del gioco, quando è uscito e in quanti si gioca."),
    "Hide the game without deleting it. Find it again in Settings > Home > Show hidden games.": (
        "Oculta el juego sin borrarlo. Encuéntralo en Ajustes > Inicio > Mostrar juegos ocultos.",
        "ゲームを消さずに隠します。設定 > ホーム > 隠したゲームを表示 で見つけられます。",
        "Esconda o jogo sem apagá-lo. Encontre-o em Configurações > Tela inicial > Mostrar jogos ocultos.",
        "Nascondi il gioco senza cancellarlo. Ritrovalo in Impostazioni > Home > Mostra giochi nascosti."),
    "Change the name you see without renaming any files.": (
        "Cambia el nombre que ves sin renombrar los archivos.",
        "ファイル名を変えずに、表示名だけ変えます。",
        "Mude o nome exibido sem renomear arquivos.",
        "Cambia il nome che vedi senza rinominare i file."),
    "Delete the game files, covers and cheats. On USB, this only works on FAT32 drives.": (
        "Borra los archivos del juego, las carátulas y los trucos. En USB solo funciona en FAT32.",
        "ゲームのファイル、カバー、チートを消します。USBではFAT32のドライブのみ使えます。",
        "Apague os arquivos do jogo, as capas e as trapaças. Em USB, só funciona em FAT32.",
        "Cancella file di gioco, copertine e trucchi. Su USB funziona solo con unità FAT32."),
    "Delete saves too": (
        "Borrar partidas",
        "セーブも削除",
        "Apagar saves também",
        "Elimina anche i salvataggi"),
    "Your saves stay because you have another copy of this game.": (
        "Las partidas se conservan porque tienes otra copia del juego.",
        "同じゲームがもう1つあるので、セーブは残ります。",
        "Seus saves ficam porque há outra cópia do jogo.",
        "I salvataggi restano perché hai un’altra copia del gioco."),
    "Only deletes this game's separate saves. Shared cards, named cards, mod saves and Wii saves stay.": (
        "Borra solo las partidas separadas de este juego. Conserva las tarjetas compartidas o con nombre y las partidas de mods o de Wii.",
        "このゲーム専用のセーブだけを消します。共用カード、名前付きカード、MODやWiiのセーブは残ります。",
        "Apaga só os saves separados deste jogo. Cartões compartilhados, cartões com nome, saves de mods e da Wii ficam.",
        "Elimina solo i salvataggi separati di questo gioco. Restano le schede condivise o con nome e i salvataggi di mod e Wii."),
    "Delete the game, covers and cheats. Your saves stay unless you choose to delete them too.": (
        "Borra el juego, las carátulas y los trucos. Tus partidas se conservan salvo que también elijas borrarlas.",
        "ゲーム、カバー、チートを消します。セーブは自分で選ばない限り残ります。",
        "Apague o jogo, as capas e as trapaças. Seus saves ficam, a menos que você escolha apagá-los também.",
        "Elimina il gioco, le copertine e i trucchi. I salvataggi restano se non scegli di eliminarli."),
    "This permanently deletes the game files, covers and cheats.": (
        "Esto borra para siempre los archivos del juego, las carátulas y los trucos.",
        "ゲームのファイル、カバー、チートが消え、元に戻せません。",
        "Isso apaga de vez os arquivos do jogo, as capas e as trapaças.",
        "Elimina per sempre i file del gioco, le copertine e i trucchi."),
    "Play with the cheats and settings shown here.": (
        "Juega con los trucos y ajustes que ves aquí.",
        "ここに表示されたチートと設定で遊びます。",
        "Jogue com as trapaças e ajustes desta tela.",
        "Gioca con i trucchi e le impostazioni di questa pagina."),
    "Press A to choose cheats for this game.": (
        "Pulsa A para elegir trucos para este juego.",
        "Aでこのゲームのチートを選べます。",
        "Aperte A para escolher trapaças para este jogo.",
        "Premi A per scegliere i trucchi per questo gioco."),
    "On Home, press 1 to find your favorites.": (
        "En Inicio, pulsa 1 para encontrar tus favoritos.",
        "ホームで1を押すとお気に入りを探せます。",
        "Na tela inicial, aperte 1 para achar seus favoritos.",
        "Nella Home premi 1 per trovare i preferiti."),
    "Change the read speed and controls for this game.": (
        "Cambia la velocidad de lectura y los controles de este juego.",
        "このゲームの読み込み速度や操作を変えます。",
        "Mude a velocidade de leitura e os controles deste jogo.",
        "Cambia la velocità di lettura e i comandi di questo gioco."),
    "Change the picture, language and other options for this game only.": (
        "Cambia la imagen, el idioma y otras opciones solo para este juego.",
        "このゲームだけ画面や言語などの設定を変えられます。",
        "Mude a imagem, o idioma e outras opções só para este jogo.",
        "Cambia immagine, lingua e altre opzioni solo per questo gioco."),
    "Press A to see the box up close.": (
        "Pulsa A para ver la caja de cerca.",
        "Aで箱を大きく表示します。",
        "Aperte A para ver a caixa de perto.",
        "Premi A per vedere la confezione da vicino."),
    "Press A to spin the disc.": (
        "Pulsa A para girar el disco.",
        "Aでディスクを回せます。",
        "Aperte A para girar o disco.",
        "Premi A per far girare il disco."),
    "Hold HOME for two seconds to quit a GameCube game (HOME and Minus on a Wii Remote alone). With HOME or buttons, you can also hold L, R, Z and Start on a GameCube controller.": (
        "Mantén HOME dos segundos para salir de un juego de GameCube (HOME y Menos si solo usas un mando de Wii). Con HOME o botones, también puedes mantener L, R, Z y Start en un mando de GameCube.",
        "ゲームキューブのゲームをやめるにはHOMEを2秒押します（WiiリモコンだけならHOMEと－）。「HOMEまたはボタン」なら、GCコントローラーでL、R、Z、Startを長押ししても戻れます。",
        "Segure HOME por dois segundos para sair de um jogo de GameCube (HOME e Menos se só usar um Wii Remote). Em HOME ou botões, também dá para segurar L, R, Z e Start no controle de GameCube.",
        "Tieni premuto HOME per due secondi per uscire da un gioco GameCube (HOME e Meno se usi solo il telecomando Wii). Con HOME o pulsanti, puoi tenere premuti L, R, Z e Start sul controller GameCube."),
    "Hold 1 and press HOME to take a picture (hold L and R, then press Down on GameCube). Pictures are saved when RiftWii opens again, but some games and mods don't support this.": (
        "Mantén 1 y pulsa HOME para tomar una foto (en GameCube, mantén L y R y pulsa Abajo). Las fotos se guardan al volver a RiftWii, pero algunos juegos y mods no lo permiten.",
        "1を押しながらHOMEで撮影します（GCコントローラーではLとRを押しながら下）。RiftWiiを開き直すと保存されますが、一部のゲームやMODでは使えません。",
        "Segure 1 e aperte HOME para tirar uma foto (no GameCube, segure L e R e aperte Baixo). As fotos são salvas ao abrir o RiftWii de novo, mas alguns jogos e mods não aceitam isso.",
        "Tieni premuto 1 e premi HOME per fare una foto (su GameCube, tieni L e R e premi Giù). Le foto si salvano quando riapri RiftWii, ma alcuni giochi e mod non supportano la funzione."),
    "Blinks while a game loads or a disc is copied.": (
        "Parpadea al cargar un juego o copiar un disco.",
        "ゲームの読み込み中やディスクのコピー中に点滅します。",
        "Pisca ao carregar um jogo ou copiar um disco.",
        "Lampeggia mentre si carica un gioco o si copia un disco."),
    "Choose the card GameCube games use unless you pick another for a game.": (
        "Elige la tarjeta que usarán los juegos de GameCube si no eliges otra para un juego.",
        "ゲーム別に選んでいないときに使うメモリーカードを選べます。",
        "Escolha o cartão que os jogos de GameCube usam se você não escolher outro para o jogo.",
        "Scegli la memory card usata dai giochi GameCube se non ne scegli un’altra per un gioco."),
    "Keeps the last five copies of each card so you can restore an older save.": (
        "Guarda las últimas cinco copias de cada tarjeta para recuperar partidas anteriores.",
        "カードごとに5つ前までのコピーを残し、前のセーブに戻せます。",
        "Guarda as últimas cinco cópias de cada cartão para restaurar saves antigos.",
        "Conserva le ultime cinque copie di ogni memory card per recuperare un vecchio salvataggio."),
    "Remembers what you play so you can find recent games on Home.": (
        "Recuerda a qué juegas para que encuentres tus juegos recientes en Inicio.",
        "遊んだゲームを記録し、ホームで最近のゲームを見つけやすくします。",
        "Lembra o que você joga para achar jogos recentes na tela inicial.",
        "Ricorda a cosa giochi per ritrovare i giochi recenti nella Home."),
    "Starts your last game after five seconds. Press any button to cancel.": (
        "Inicia tu último juego tras cinco segundos. Pulsa cualquier botón para cancelar.",
        "5秒で前のゲームを始めます。どのボタンでも中止できます。",
        "Inicia seu último jogo após cinco segundos. Aperte qualquer botão para cancelar.",
        "Avvia l’ultimo gioco dopo cinque secondi. Premi un pulsante qualsiasi per annullare."),
    "Show the games you hid. Parental controls still apply.": (
        "Muestra los juegos que ocultaste. El control parental sigue activo.",
        "隠したゲームを表示します。保護者による制限はそのままです。",
        "Mostra os jogos que você ocultou. O controle parental continua valendo.",
        "Mostra i giochi che hai nascosto. Il controllo parentale resta attivo."),
    "Open Home on the first page or the page with your last game.": (
        "Abre Inicio en la primera página o en la de tu último juego.",
        "ホームを最初のページか、前に遊んだゲームのページから開きます。",
        "Abra a tela inicial na primeira página ou na do último jogo.",
        "Apri la Home sulla prima pagina o su quella dell’ultimo gioco."),
    "Choose the order on Home. To move a game in your own order, hold B and press A.": (
        "Elige el orden de Inicio. En tu propio orden, mantén B y pulsa A para mover un juego.",
        "ホームの並び順を選べます。自分で並べるときはBを押しながらAでゲームを動かします。",
        "Escolha a ordem da tela inicial. Na sua própria ordem, segure B e aperte A para mover um jogo.",
        "Scegli l’ordine della Home. Nel tuo ordine, tieni B e premi A per spostare un gioco."),
    "Choose when the menu music fades out as you start a game.": (
        "Elige cuándo se apaga la música del menú al iniciar un juego.",
        "ゲームを始めるときにメニューの曲が消えるタイミングを選べます。",
        "Escolha quando a música do menu diminui ao iniciar um jogo.",
        "Scegli quando la musica del menu sfuma all’avvio di un gioco."),
    "Show the game's box or the steps as it starts. Press any button to see the steps from the box.": (
        "Muestra la caja o los pasos al iniciar el juego. Desde la caja, pulsa cualquier botón para ver los pasos.",
        "ゲーム開始時に箱か起動の流れを表示します。箱の画面ではどのボタンでも起動の流れを表示できます。",
        "Mostre a caixa ou as etapas na inicialização. Na caixa, aperte qualquer botão para ver as etapas.",
        "Mostra la confezione o i passaggi all’avvio. Dalla confezione premi un tasto qualsiasi per vedere i passaggi."),
    "Play the game's music when you open its page.": (
        "Reproduce la música del juego al abrir su página.",
        "ゲームのページを開くと、そのゲームの曲が流れます。",
        "Toca a música do jogo quando você abre a página dele.",
        "Riproduce la musica del gioco quando apri la sua pagina."),
    "Show the disc under the box on the game's page.": (
        "Muestra el disco debajo de la caja en la página del juego.",
        "ゲームのページで箱の下にディスクを表示します。",
        "Mostra o disco embaixo da caixa na página do jogo.",
        "Mostra il disco sotto la confezione nella pagina del gioco."),
    "Play music while you use the menu.": (
        "Pon música mientras usas el menú.",
        "メニューを使う間、曲を流します。",
        "Toca música enquanto você usa o menu.",
        "Riproduce musica mentre usi il menu."),
    "No music found. Pick a theme with music or add music.ogg to sd:/riftwii.": (
        "No hay música. Elige un tema con música o pon music.ogg en sd:/riftwii.",
        "曲が見つかりません。曲のあるテーマを選ぶか、music.oggをsd:/riftwiiに入れてください。",
        "Nenhuma música encontrada. Escolha um tema com música ou coloque music.ogg em sd:/riftwii.",
        "Nessuna musica trovata. Scegli un tema con musica o metti music.ogg in sd:/riftwii."),
    "Choose a server to play online. NoSSL keeps the game's own server without https. For Custom, set wfc_domain in settings.txt.": (
        "Elige un servidor para jugar en línea. NoSSL usa el servidor del propio juego sin https. Para usar uno propio, pon wfc_domain en settings.txt.",
        "対戦に使うサーバーを選べます。NoSSLはゲーム本来のサーバーをhttpsなしで使います。カスタムを使うにはsettings.txtのwfc_domainを設定してください。",
        "Escolha um servidor para jogar online. NoSSL usa o servidor do próprio jogo sem https. Para usar um próprio, defina wfc_domain em settings.txt.",
        "Scegli un server per giocare online. NoSSL usa il server del gioco senza https. Per usarne uno tuo, imposta wfc_domain in settings.txt."),
    "Without https": (
        "Sin https",
        "httpsなし",
        "Sem https",
        "Senza https"),
    "Let RiftWii get files and updates online. Your saved files still work when this is off.": (
        "Permite que RiftWii descargue archivos y actualizaciones. Los que ya guardaste siguen funcionando aunque lo desactives.",
        "RiftWiiがファイルや更新をダウンロードします。オフでも保存済みのファイルは使えます。",
        "Deixa o RiftWii baixar arquivos e atualizações. Os arquivos já salvos funcionam mesmo com isso desligado.",
        "Consente a RiftWii di scaricare file e aggiornamenti. I file già salvati funzionano anche se lo disattivi."),
    "Get covers for emulator games instead of adding them yourself.": (
        "Descarga carátulas para juegos de emulador sin tener que ponerlas tú.",
        "エミュレーターのゲームのカバーを、自分で入れずにダウンロードできます。",
        "Baixe capas de jogos de emulador sem precisar colocá-las à mão.",
        "Scarica le copertine dei giochi emulati senza aggiungerle a mano."),
    "Get missing covers from SteamGridDB after adding your key.": (
        "Descarga carátulas que faltan de SteamGridDB después de añadir tu clave.",
        "キーを入れると、足りないカバーをSteamGridDBから取得します。",
        "Baixe capas que faltam do SteamGridDB depois de adicionar sua chave.",
        "Scarica da SteamGridDB le copertine mancanti dopo aver inserito la chiave."),
    "Enter your SteamGridDB key. Only the last four characters are shown.": (
        "Escribe tu clave de SteamGridDB. Solo se ven los últimos cuatro caracteres.",
        "SteamGridDBのキーを入力してください。最後の4文字だけが表示されます。",
        "Digite sua chave do SteamGridDB. Só aparecem os quatro últimos caracteres.",
        "Inserisci la chiave SteamGridDB. Si vedono solo gli ultimi quattro caratteri."),
    "Remove the key without deleting your covers.": (
        "Borra la clave sin borrar tus carátulas.",
        "カバーを残したままキーを消します。",
        "Apague a chave sem excluir suas capas.",
        "Togli la chiave senza cancellare le copertine."),
    "Gets up-to-date names for your games.": (
        "Descarga los nombres actualizados de tus juegos.",
        "ゲームの名前を新しくします。",
        "Baixa os nomes atualizados dos seus jogos.",
        "Scarica i nomi aggiornati dei tuoi giochi."),
    "Checks your Wii's internet connection.": (
        "Comprueba si tu Wii tiene internet.",
        "Wiiがインターネットにつながるか確認します。",
        "Testa a conexão da sua Wii com a internet.",
        "Controlla se la Wii si collega a Internet."),
    "Browse and download homebrew apps.": (
        "Explora y descarga apps caseras.",
        "Homebrewアプリを探してダウンロードできます。",
        "Veja e baixe apps homebrew.",
        "Cerca e scarica app homebrew."),
    "Downloads the covers Home is missing.": (
        "Descarga las carátulas que faltan en Inicio.",
        "ホームにないカバーをダウンロードします。",
        "Baixa as capas que faltam na tela inicial.",
        "Scarica le copertine che mancano nella Home."),
    "Downloads all available 3D covers instead of waiting until you scroll to each game.": (
        "Descarga todas las carátulas 3D disponibles sin esperar a que pases por cada juego.",
        "ゲームを1つずつ表示しなくても、見つかった3Dカバーをまとめてダウンロードします。",
        "Baixa todas as capas 3D disponíveis sem esperar você passar por cada jogo.",
        "Scarica tutte le copertine 3D disponibili senza aspettare che scorri fino a ogni gioco."),
    "Turn rumble on or off for GameCube controllers in games.": (
        "Activa o desactiva la vibración de los mandos de GameCube en los juegos.",
        "ゲーム中のGCコントローラーの振動をオンかオフにできます。",
        "Ligue ou desligue a vibração dos controles de GameCube nos jogos.",
        "Attiva o disattiva la vibrazione dei controller GameCube nei giochi."),
    "Turn Wii Remote rumble on or off. Each game can have its own setting.": (
        "Activa o desactiva la vibración del mando de Wii. Cada juego puede tener su propio ajuste.",
        "Wiiリモコンの振動をオンかオフにできます。ゲームごとにも設定できます。",
        "Ligue ou desligue a vibração do Wii Remote. Cada jogo pode ter seu próprio ajuste.",
        "Attiva o disattiva la vibrazione del telecomando Wii. Ogni gioco può avere la sua impostazione."),
    "See which buttons your controllers are pressing.": (
        "Mira qué botones pulsas en tus mandos.",
        "コントローラーで押しているボタンが分かります。",
        "Veja quais botões você está apertando nos controles.",
        "Vedi quali pulsanti premi sui controller."),
    "Copy your controller layouts from Nintendont.": (
        "Copia la configuración de tus mandos desde Nintendont.",
        "Nintendontからボタンの設定をコピーします。",
        "Copie sua configuração de botões do Nintendont.",
        "Copia le impostazioni dei pulsanti da Nintendont."),
    "Adjust sticks that drift and triggers that don't reach all the way.": (
        "Ajusta las palancas que se mueven solas y los gatillos que no llegan al fondo.",
        "勝手に動くスティックや、最後まで押せないトリガーを調整します。",
        "Ajuste analógicos que se mexem sozinhos e gatilhos que não vão até o fim.",
        "Regola le levette che si muovono da sole e i grilletti che non arrivano in fondo."),
    "Let games and menus use USB controllers, keyboards and mice.": (
        "Permite usar mandos, teclados y ratones USB en los juegos y menús.",
        "ゲームやメニューでUSBコントローラー、キーボード、マウスを使えます。",
        "Use controles, teclados e mouses USB nos jogos e menus.",
        "Usa controller, tastiere e mouse USB nei giochi e nei menu."),
    "Use a PIN to lock or hide games by age rating.": (
        "Usa un PIN para bloquear u ocultar juegos por edad.",
        "暗証番号を使って、対象年齢に応じてゲームを制限したり隠したりします。",
        "Use um PIN para bloquear ou esconder jogos por faixa etária.",
        "Usa un PIN per bloccare o nascondere i giochi in base all’età."),
    "Bring your saves over without changing your Nintendont files.": (
        "Trae tus partidas sin cambiar los archivos de Nintendont.",
        "Nintendontのファイルを変えずにセーブをコピーします。",
        "Traga seus saves sem mudar os arquivos do Nintendont.",
        "Porta i salvataggi senza cambiare i file di Nintendont."),
    "Learn how to get started with RiftWii.": (
        "Aprende a usar RiftWii.",
        "RiftWiiの使い方を学べます。",
        "Aprenda a usar o RiftWii.",
        "Impara a usare RiftWii."),
    "Learn how to set up a USB drive.": (
        "Aprende a preparar una unidad USB.",
        "USBドライブの準備の仕方が分かります。",
        "Aprenda a preparar uma unidade USB.",
        "Scopri come preparare un’unità USB."),
    "See the main changes in this version.": (
        "Mira los cambios principales de esta versión.",
        "このバージョンの主な変更を見られます。",
        "Veja as principais mudanças desta versão.",
        "Guarda le novità principali di questa versione."),
    "Some RiftWii features are off for testing. Clear these settings unless you were asked to keep them.": (
        "Algunas funciones están desactivadas por una prueba. Borra esos ajustes salvo que te hayan pedido dejarlos.",
        "テストのため一部の機能がオフです。そのままにする理由がなければ解除してください。",
        "Algumas funções estão desligadas para testes. Limpe esses ajustes, a menos que tenham pedido para mantê-los.",
        "Alcune funzioni sono spente per prova. Cancella queste impostazioni se non ti hanno chiesto di tenerle."),
    "See who helped make RiftWii and how you can share it.": (
        "Mira quién ayudó a crear RiftWii y cómo puedes compartirlo.",
        "RiftWiiを作った人やライセンスを見られます。",
        "Veja quem ajudou a criar o RiftWii e como você pode compartilhá-lo.",
        "Scopri chi ha aiutato a creare RiftWii e come puoi condividerlo."),
    "Restore the default settings without deleting your games, saves or mods.": (
        "Restaura los ajustes iniciales sin borrar tus juegos, partidas ni mods.",
        "ゲームやセーブ、MODを消さずに、設定を元に戻します。",
        "Restaure os ajustes iniciais sem apagar jogos, saves ou mods.",
        "Ripristina le impostazioni iniziali senza cancellare giochi, salvataggi o mod."),
    "Find mod packs shared from a computer when RiftWii looks for games.": (
        "Busca packs de mods compartidos desde un ordenador al buscar juegos.",
        "ゲームを探すときに、パソコンで共有したMODパックも探します。",
        "Encontra pacotes de mods compartilhados por um computador ao procurar jogos.",
        "Trova i pacchetti mod condivisi da un computer quando RiftWii cerca i giochi."),
    "Only looks for computers listed in your mod packs.": (
        "Solo busca los ordenadores que indican tus packs de mods.",
        "MODパックで指定したパソコンだけを探します。",
        "Só procura os computadores indicados nos pacotes de mods.",
        "Cerca solo i computer indicati nei tuoi pacchetti mod."),
    "Copies all files from shared packs again the next time you start a game.": (
        "Vuelve a copiar todos los archivos de los packs compartidos la próxima vez que inicies un juego.",
        "次にゲームを始めるとき、共有パックのファイルをすべてコピーし直します。",
        "Copia de novo todos os arquivos dos pacotes compartilhados quando você iniciar um jogo.",
        "Ricopia tutti i file dei pacchetti condivisi al prossimo avvio di un gioco."),
    "Copy a Wii disc to SD or USB so you can play without the disc.": (
        "Copia un disco de Wii a la SD o al USB para jugar sin el disco.",
        "WiiディスクをSDカードやUSBにコピーして、ディスクなしで遊べます。",
        "Copie um disco Wii para SD ou USB para jogar sem ele.",
        "Copia un disco Wii su SD o USB per giocare senza disco."),
    "Add channels or copy saves and Miis between your Wii and its backup.": (
        "Añade canales o copia partidas y Miis entre tu Wii y su copia.",
        "チャンネルを追加したり、Wiiとそのコピーの間でセーブやMiiを移したりできます。",
        "Adicione canais ou copie saves e Miis entre a Wii e a cópia dela.",
        "Aggiungi canali o copia salvataggi e Mii tra la Wii e la sua copia."),
    "Skip SD games but keep using mods, themes and saves from the card.": (
        "Omite los juegos de la SD pero sigue usando sus mods, temas y partidas.",
        "SDカードのゲームは探さず、MODやテーマ、セーブは引き続き使います。",
        "Pula os jogos do SD, mas continua usando mods, temas e saves do cartão.",
        "Salta i giochi su SD ma continua a usare mod, temi e salvataggi della scheda."),
    "Add more folders where RiftWii looks for games.": (
        "Añade carpetas donde RiftWii buscará juegos.",
        "RiftWiiがゲームを探すフォルダを追加できます。",
        "Adicione outras pastas onde o RiftWii procura jogos.",
        "Aggiungi altre cartelle in cui RiftWii cerca i giochi."),
    "Add a folder where RiftWii looks for mod packs.": (
        "Añade una carpeta donde RiftWii buscará packs de mods.",
        "RiftWiiがMODパックを探すフォルダを追加できます。",
        "Adicione uma pasta onde o RiftWii procura pacotes de mods.",
        "Aggiungi una cartella in cui RiftWii cerca pacchetti mod."),
    "Look for games again and retry missing covers.": (
        "Vuelve a buscar juegos y carátulas que faltan.",
        "ゲームと足りないカバーをもう一度探します。",
        "Procure jogos e capas que faltam de novo.",
        "Cerca di nuovo giochi e copertine mancanti."),
    "See which parts of the USB drive RiftWii couldn't read and how to fix them.": (
        "Mira qué partes de la unidad USB no pudo leer RiftWii y cómo arreglarlo.",
        "USBドライブの読めなかった場所と対処方法を見られます。",
        "Veja quais partes da unidade USB o RiftWii não leu e como resolver.",
        "Vedi quali parti dell’unità USB RiftWii non legge e come risolvere."),
    "Checks for a newer version of RiftWii.": (
        "Busca una versión más nueva de RiftWii.",
        "RiftWiiの新しいバージョンを確認します。",
        "Procura uma versão mais nova do RiftWii.",
        "Cerca una versione più recente di RiftWii."),
    "Send details about a problem and get a link you can share.": (
        "Envía los detalles de un problema y recibe un enlace para compartir.",
        "問題の情報を送って、共有できるリンクを受け取ります。",
        "Envie detalhes de um problema e receba um link para compartilhar.",
        "Invia i dettagli del problema e ricevi un link da condividere."),
    "Send RiftWii's log to a USB Gecko in slot B so you can read it on a computer.": (
        "Envía el registro de RiftWii a un USB Gecko en la ranura B para leerlo en un ordenador.",
        "RiftWiiのログをスロットBのUSB Geckoに送り、パソコンで読めるようにします。",
        "Envia o registro do RiftWii ao USB Gecko no slot B para ler no computador.",
        "Invia il registro di RiftWii a un USB Gecko nello slot B per leggerlo sul computer."),
    "Use WiiRD to check games for bugs. Pause at start waits for your computer before play begins.": (
        "Usa WiiRD para buscar fallos. Pausar al inicio espera a tu ordenador antes de empezar.",
        "WiiRDでゲームの問題を調べられます。開始時に一時停止すると、パソコンの操作を待ちます。",
        "Use o WiiRD para investigar erros. Pausar no início espera pelo computador antes de começar.",
        "Usa WiiRD per cercare errori. Pausa all’avvio aspetta il computer prima di iniziare."),
    "Add, update or remove the channel that opens RiftWii from the Wii Menu.": (
        "Añade, actualiza o quita el canal que abre RiftWii desde el menú de Wii.",
        "WiiメニューからRiftWiiを開くチャンネルを追加、更新、削除します。",
        "Adicione, atualize ou remova o canal que abre o RiftWii no Menu Wii.",
        "Aggiungi, aggiorna o rimuovi il canale che apre RiftWii dal menu Wii."),
    "RiftWii {1} is out (you have {2}). Update now?": (
        "RiftWii {1} ya está disponible (tienes la {2}). ¿Actualizar ahora?",
        "RiftWii {1}が出ました（今は{2}です）。今すぐ更新しますか？",
        "O RiftWii {1} já saiu (você tem a {2}). Atualizar agora?",
        "RiftWii {1} è disponibile (hai la {2}). Aggiornare ora?"),
    "Skip this update?": (
        "¿Saltar esta actualización?",
        "この更新を見送りますか？",
        "Pular esta atualização?",
        "Saltare questo aggiornamento?"),
    "RiftWii {1} is out. Go to Settings > Online > Check for updates.": (
        "Ya salió RiftWii {1}. Ve a Ajustes > En línea > Buscar actualizaciones.",
        "RiftWii {1}が出ました。設定 > オンライン > 更新を確認 を選んでください。",
        "O RiftWii {1} já saiu. Vá a Configurações > Online > Buscar atualizações.",
        "È uscito RiftWii {1}. Vai a Impostazioni > Online > Cerca aggiornamenti."),
    "Your music starts when the USB drive is ready.": (
        "Tu música sonará cuando la unidad USB esté lista.",
        "USBドライブの準備ができると音楽が流れます。",
        "Sua música toca quando a unidade USB estiver pronta.",
        "La tua musica parte quando l’unità USB è pronta."),
    "Nothing in {1} played. Press A to pick other music.": (
        "No se pudo reproducir nada de {1}. Pulsa A para elegir otra música.",
        "{1}の音楽を再生できません。Aで別の音楽を選べます。",
        "Não deu para tocar nada de {1}. Aperte A para escolher outra música.",
        "Impossibile riprodurre {1}. Premi A per scegliere altra musica."),
    "Choose a song, playlist or folder for the menu.": (
        "Elige una canción, lista o carpeta para el menú.",
        "メニューで流す曲、リスト、フォルダを選べます。",
        "Escolha uma música, lista ou pasta para o menu.",
        "Scegli un brano, una playlist o una cartella per il menu."),
    "A test setting sends games back to the Wii Menu. Press A to clear it.": (
        "Un ajuste de prueba te devuelve al menú de Wii. Pulsa A para quitarlo.",
        "テスト設定でWiiメニューに戻ります。Aで解除できます。",
        "Um ajuste de teste faz o jogo voltar ao Menu Wii. Aperte A para desativá-lo.",
        "Un’opzione di prova fa tornare al menu Wii. Premi A per toglierla."),
    "Quit from the HOME Menu to return to the Wii Menu.": (
        "Sal del juego desde HOME para volver al menú de Wii.",
        "HOMEメニューからゲームをやめるとWiiメニューに戻ります。",
        "Saia pelo menu HOME para voltar ao Menu Wii.",
        "Esci dal menu HOME per tornare al menu Wii."),
    "Quit from the HOME Menu to return to RiftWii.": (
        "Sal del juego desde HOME para volver a RiftWii.",
        "HOMEメニューからゲームをやめるとRiftWiiに戻ります。",
        "Saia pelo menu HOME para voltar ao RiftWii.",
        "Esci dal menu HOME per tornare a RiftWii."),
    "Install the RiftWii channel to return here when you quit a game.": (
        "Instala el canal de RiftWii para volver aquí al salir de un juego.",
        "RiftWiiチャンネルを入れると、ゲームをやめたときにここへ戻れます。",
        "Instale o Canal RiftWii para voltar aqui ao sair de um jogo.",
        "Installa il canale RiftWii per tornare qui quando esci da un gioco."),
    "Show the disc on Home. A disc still plays when this is off, and you can turn it back on here.": (
        "Muestra el disco en Inicio. Un disco se puede jugar aunque esto esté desactivado, y aquí puedes volver a activarlo.",
        "ホームにディスクを表示します。オフでもディスクは遊べます。ここでまたオンにできます。",
        "Mostra o disco na tela inicial. Um disco ainda funciona com isto desligado, e você pode ligar de novo aqui.",
        "Mostra il disco nella Home. Un disco si avvia anche con questa opzione spenta, e qui puoi riattivarla."),
    "Change how games look on your TV.": (
        "Cambia cómo se ven los juegos en tu tele.",
        "テレビでのゲームの見え方を変えます。",
        "Mude como os jogos aparecem na TV.",
        "Cambia come si vedono i giochi sulla TV."),
    "Choose the language, saves and other settings games use.": (
        "Elige el idioma, los guardados y otros ajustes de los juegos.",
        "ゲームの言語やセーブ先などを選べます。",
        "Escolha o idioma, os saves e outros ajustes dos jogos.",
        "Scegli lingua, salvataggi e altre impostazioni dei giochi."),
    "Set up your controllers and their buttons.": (
        "Configura tus mandos y sus botones.",
        "コントローラーやボタンを設定できます。",
        "Configure seus controles e os botões.",
        "Configura i controller e i loro pulsanti."),
    "Choose what Home shows and how it looks.": (
        "Elige qué muestra Inicio y cómo se ve.",
        "ホームに表示するものや見た目を選べます。",
        "Escolha o que aparece na tela inicial e como ela fica.",
        "Scegli cosa mostra la Home e come appare."),
    "Change the menu's look, language and sound.": (
        "Cambia el aspecto, el idioma y el sonido del menú.",
        "メニューの見た目、言語、音を変えます。",
        "Mude a aparência, o idioma e o som do menu.",
        "Cambia aspetto, lingua e suoni del menu."),
    "Set up downloads, online play and updates.": (
        "Configura las descargas, el juego en línea y las actualizaciones.",
        "ダウンロードやオンラインプレイ、更新の設定です。",
        "Configure downloads, jogo online e atualizações.",
        "Configura download, gioco online e aggiornamenti."),
    "Find games and mods or copy a Wii disc.": (
        "Busca juegos y mods o copia un disco de Wii.",
        "ゲームやMODを探したり、Wiiディスクをコピーしたりできます。",
        "Encontre jogos e mods ou copie um disco de Wii.",
        "Trova giochi e mod o copia un disco Wii."),
    "Get help, see what's new or report a problem.": (
        "Busca ayuda, mira las novedades o avisa de un problema.",
        "ヘルプや新しい変更を見たり、問題を報告したりできます。",
        "Veja a ajuda e as novidades ou envie um relato de problema.",
        "Trova aiuto, leggi le novità o segnala un problema."),
    "Download homebrew apps.": (
        "Descarga apps caseras.",
        "Homebrewアプリをダウンロードします。",
        "Baixe apps homebrew.",
        "Scarica app homebrew."),
    "Test USB controllers": (
        "Probar mandos USB",
        "USBコントローラーをテスト",
        "Testar controles USB",
        "Prova controller USB"),
    "Calibrate GameCube pads": (
        "Ajustar mandos de GameCube",
        "GCコントローラーを調整",
        "Calibrar controles GC",
        "Calibra i pad GameCube"),
    "Auto-start last game": (
        "Inicio automático",
        "前のゲームを自動で開始",
        "Iniciar último jogo",
        "Avvio ultimo gioco"),
    "Hide Home clock": (
        "Ocultar reloj de Inicio",
        "ホームの時計を隠す",
        "Ocultar relógio inicial",
        "Nascondi orologio Home"),
    "Game page music": (
        "Música de cada juego",
        "ゲーム画面の音楽",
        "Música da página do jogo",
        "Musica pagina gioco"),
    "USB drive issues": (
        "Problemas de USB",
        "USBドライブの問題",
        "Problemas de USB",
        "Problemi unità USB"),
    "Update game names": (
        "Actualizar nombres",
        "ゲーム名を更新",
        "Atualizar nomes",
        "Aggiorna nomi dei giochi"),
    "Test network": (
        "Probar conexión",
        "接続をテスト",
        "Testar conexão",
        "Prova connessione"),
    "Check for updates": (
        "Buscar actualizaciones",
        "更新を確認",
        "Buscar atualizações",
        "Cerca aggiornamenti"),
    "RiftWii channel": (
        "Canal de RiftWii",
        "RiftWiiチャンネル",
        "Canal RiftWii",
        "Canale RiftWii"),
    "Choose the settings your emulators start with.": (
        "Elige los ajustes iniciales de tus emuladores.",
        "エミュレーターを開くときの設定を選べます。",
        "Escolha os ajustes iniciais dos emuladores.",
        "Scegli le impostazioni iniziali degli emulatori."),
    "Choose a menu language or use the Wii's setting.": (
        "Elige el idioma del menú o usa el de la Wii.",
        "メニューの言語を選ぶか、Wii本体の設定に合わせます。",
        "Escolha o idioma do menu ou use o da Wii.",
        "Scegli la lingua del menu o usa quella della Wii."),
    "Softens flicker. Turn it off for a sharper picture.": (
        "Reduce el parpadeo. Desactívalo para ver la imagen más nítida.",
        "ちらつきを減らします。オフにするとくっきり見えます。",
        "Reduz a cintilação. Desligue para deixar a imagem mais nítida.",
        "Riduce lo sfarfallio. Disattivalo per un’immagine più nitida."),
    "Choose 4:3 or widescreen for games that can switch.": (
        "Elige 4:3 o pantalla ancha en los juegos que lo permiten.",
        "対応するゲームで4:3かワイド画面を選べます。",
        "Escolha 4:3 ou tela larga nos jogos compatíveis.",
        "Scegli 4:3 o schermo panoramico nei giochi compatibili."),
    "Choose the game's language. Some games won't start in one they don't have.": (
        "Elige el idioma del juego. Algunos juegos no arrancan en uno que no tienen.",
        "ゲームの言語を選びます。入っていない言語では起動しないゲームもあります。",
        "Escolha o idioma do jogo. Alguns jogos não iniciam num idioma que não têm.",
        "Scegli la lingua del gioco. Alcuni giochi non partono in una lingua che non hanno."),
    "Choose a game cIOS or let RiftWii pick one that works.": (
        "Elige un cIOS para el juego o deja que RiftWii elija uno que funcione.",
        "ゲーム用cIOSを選ぶか、RiftWiiに任せます。",
        "Escolha um cIOS para o jogo ou deixe o RiftWii escolher um que funcione.",
        "Scegli un cIOS o lascia che RiftWii ne trovi uno che funzioni."),
    "Show Wii channels that aren't games on Home too.": (
        "Muestra también en Inicio los canales de Wii que no son juegos.",
        "ゲーム以外のWiiチャンネルもホームに表示します。",
        "Mostra na tela inicial os canais Wii que não são jogos.",
        "Mostra nella Home anche i canali Wii che non sono giochi."),
    "Choose how round the channel tiles are or use the theme's shape.": (
        "Elige cómo redondear los canales o usa la forma del tema.",
        "チャンネルの角の丸さを選ぶか、テーマに合わせます。",
        "Escolha quanto arredondar os canais ou use a forma do tema.",
        "Scegli quanto arrotondare i riquadri o usa la forma del tema."),
    "Put a white background behind channel banners.": (
        "Pon un fondo blanco detrás de los banners de canales.",
        "チャンネルのバナーに白い背景をつけます。",
        "Coloca um fundo branco atrás dos banners dos canais.",
        "Mette uno sfondo bianco dietro i banner dei canali."),
    "Roomy makes Names and Channels tiles smaller and farther apart.": (
        "La vista amplia deja más espacio entre los nombres y los canales.",
        "ゆったり表示では名前やチャンネルが小さくなり、間が広がります。",
        "O modo Amplo diminui os blocos de nomes e canais e deixa mais espaço entre eles.",
        "La vista Ampio riduce i riquadri di nomi e canali e lascia più spazio tra loro."),
    "Point at a page edge and press A to open that page.": (
        "Apunta al borde de otra página y pulsa A para abrirla.",
        "横のページを指してAで開けます。",
        "Aponte para a beira de outra página e aperte A para abri-la.",
        "Punta al bordo di un'altra pagina e premi A per aprirla."),
    "Match the menu to your TV so pictures keep their shape.": (
        "Ajusta el menú a tu tele para que las imágenes no se deformen.",
        "画像が伸びないよう、メニューをテレビに合わせます。",
        "Ajusta o menu à TV para as imagens manterem a forma.",
        "Adatta il menu alla TV per non deformare le immagini."),
    "Make the menu smaller if your TV cuts off the edges.": (
        "Reduce el menú si tu tele corta los bordes.",
        "テレビで端が切れるときはメニューを小さくしてください。",
        "Diminua o menu se a TV cortar as bordas.",
        "Riduci il menu se la TV ne taglia i bordi."),
    "Change the menu's colors and pictures.": (
        "Cambia los colores y las imágenes del menú.",
        "メニューの色や画像を変えます。",
        "Mude as cores e imagens do menu.",
        "Cambia colori e immagini del menu."),
    "Preview and download themes made by other players.": (
        "Mira y descarga temas hechos por otros jugadores.",
        "みんなが作ったテーマを見てダウンロードできます。",
        "Veja e baixe temas feitos por outros jogadores.",
        "Guarda e scarica temi creati da altri giocatori."),
    "Turn on Downloads in Settings > Online first.": (
        "Primero activa Descargas en Ajustes > En línea.",
        "先に設定 > オンラインでダウンロードをオンにしてください。",
        "Primeiro, ative Downloads em Configurações > Online.",
        "Prima attiva Download in Impostazioni > Online."),
    "Choose a 12-hour or 24-hour clock for Home.": (
        "Elige un reloj de 12 o 24 horas para Inicio.",
        "ホームの時計を12時間か24時間で表示します。",
        "Escolha um relógio de 12 ou 24 horas para a tela inicial.",
        "Scegli un orologio a 12 o 24 ore per la Home."),
    "Use RiftWii's letters or the Wii Menu's.": (
        "Usa las letras de RiftWii o las del menú de Wii.",
        "RiftWiiかWiiメニューの文字を使います。",
        "Use as letras do RiftWii ou do Menu Wii.",
        "Usa i caratteri di RiftWii o quelli del menu Wii."),
    "Use Wii Menu sounds if your theme has none.": (
        "Usa los sonidos del menú de Wii si tu tema no tiene.",
        "テーマに効果音がなければ、Wiiメニューの音を使います。",
        "Usa os sons do Menu Wii se o tema não tiver sons.",
        "Usa i suoni del menu Wii se il tema non ne ha."),
    "Use Wii Menu music if your theme has none.": (
        "Usa la música del menú de Wii si tu tema no tiene.",
        "テーマに曲がなければ、Wiiメニューの曲を使います。",
        "Usa a música do Menu Wii se o tema não tiver música.",
        "Usa la musica del menu Wii se il tema non ne ha."),
    "Quiet makes the pointer click softer.": (
        "El modo suave baja el sonido del puntero.",
        "静かにするとポインターの音が小さくなります。",
        "O modo silencioso suaviza o som do ponteiro.",
        "L’opzione Basso rende più lieve il clic del puntatore."),
})
KO.update({
    "Choose where Wii games save unless a game uses its own setting.":
        "게임에서 따로 정하지 않았을 때 Wii 게임이 저장할 곳을 정해요.",
    "Choose which drive holds the Wii copy, or use USB Loader GX's copy.":
        "Wii 복사본을 둘 드라이브를 고르거나 USB Loader GX 복사본을 써요.",
    "Keep just saves, or use Wii settings and Miis too if you have a full copy.":
        "저장만 쓰거나, 전체 복사본이 있으면 Wii 설정과 Mii도 써요.",
    "Leave the adapter off.":
        "어댑터를 끈 채로 둬요.",
    "This can freeze a Wii U when starting a game from SD or USB. Use Automatic for normal play.":
        "SD나 USB에서 게임을 시작할 때 Wii U가 멈출 수 있어요. 평소에는 자동을 쓰세요.",
    "Lets you plug in the adapter after a game starts. Requires IOS 58 or d2x cIOS.":
        "게임을 시작한 뒤 어댑터를 꽂을 수 있어요. IOS 58 또는 d2x cIOS가 필요해요.",
    "Plug in the adapter before play to use GameCube controllers in free ports. Requires IOS 58 or d2x cIOS.":
        "게임 전에 어댑터를 꽂으면 빈 포트에 게임큐브 컨트롤러를 쓸 수 있어요. IOS 58 또는 d2x cIOS가 필요해요.",
    "To see your RiiTag, set riitag_id to your Discord user ID in sd:/riftwii/settings.txt.":
        "RiiTag를 보려면 sd:/riftwii/settings.txt의 riitag_id에 Discord 사용자 ID를 넣으세요.",
    "See the game you last played on your RiiTag.":
        "RiiTag에서 마지막으로 한 게임을 봐요.",
    "Your Wii U may freeze":
        "Wii U가 멈출 수 있어요",
    "The adapter can freeze your Wii U when you start a game from SD or USB. If it freezes, hold the power button to turn the console off.":
        "SD나 USB에서 게임을 시작할 때 어댑터 때문에 Wii U가 멈출 수 있어요. 멈추면 전원 버튼을 길게 눌러 끄세요.",
    "Turn on anyway":
        "그래도 켜기",
    "Turn this on only to test the adapter. You can switch back to Automatic here at any time.":
        "어댑터를 시험할 때만 켜세요. 언제든 여기에서 자동으로 돌아갈 수 있어요.",
    "Keep current":
        "유지",
    "RiftWii will reset and restart. Your per-game settings, favorites, play history, mods and parental controls stay as they are.":
        "RiftWii가 기본 설정으로 돌아가고 다시 시작해요. 게임별 설정, 즐겨찾기, 플레이 기록, 모드, 보호자 설정은 그대로예요.",
    "Default settings restored.":
        "기본 설정으로 돌아갔어요.",
    "Show games from the SD card on Home.":
        "SD 카드의 게임을 홈에 보여 줘요.",
    "Checking for updates...":
        "업데이트 확인 중...",
    "RiftWii will close while you add, update or remove its Wii Menu channel. It opens again when you're done.":
        "Wii 메뉴 채널을 추가, 업데이트 또는 삭제하는 동안 RiftWii가 닫혀요. 끝나면 다시 열려요.",
    "Show only GameCube games from USB because SD game search is off.":
        "SD 게임 찾기가 꺼져 있어 USB의 게임큐브 게임만 표시해요.",
    "Show only GameCube games from SD and USB.":
        "SD와 USB의 게임큐브 게임만 표시해요.",
    "Show all your games, or only the ones on one drive or on the Wii itself.":
        "모든 게임을 표시하거나, 한 드라이브나 Wii 본체의 게임만 표시해요.",
    "Show the front cover of each game.":
        "게임마다 앞 표지를 보여 줘요.",
    "Show 3D game boxes on a turning wheel.":
        "3D 게임 상자를 도는 바퀴 위에 배치해요.",
    "Fan out the game boxes.":
        "게임 상자를 부채꼴로 펼쳐요.",
    "Line up the game boxes on a shelf.":
        "게임 상자를 선반에 늘어놓아요.",
    "Show moving game icons like the Wii Menu.":
        "Wii 메뉴처럼 움직이는 게임 아이콘을 보여 줘요.",
    "List games by name without pictures.":
        "이미지 없이 게임 이름을 보여 줘요.",
    "This game uses the card in slot B as slot A, not the SD card.":
        "이 게임은 SD 대신 B 슬롯 카드를 A처럼 써요.",
    "This game saves to the card in slot A, not the SD card.":
        "이 게임은 SD 대신 A 슬롯 카드에 저장해요.",
    "The card is full. Make room on the Memory Card page or use a different card to save.":
        "카드가 꽉 찼어요. 메모리 카드 페이지에서 공간을 비우거나 다른 카드에 저장하세요.",
    "The card is full. Free up space on the Memory Card page before you play.":
        "카드가 꽉 찼어요. 플레이 전에 메모리 카드 페이지에서 공간을 비우세요.",
    "CTGP Revolution only plays offline here.":
        "여기서는 CTGP Revolution을 오프라인으로만 플레이해요.",
    "CTGP Revolution starts from its own channel.":
        "CTGP Revolution은 자체 채널에서 시작해요.",
    "Choose four digits that are hard to guess.":
        "맞히기 어려운 숫자 네 자리를 고르세요.",
    "Enter the same four digits.":
        "같은 숫자 네 자리를 입력하세요.",
    "The two PINs didn't match.":
        "두 PIN이 달라요.",
    "Change the four-digit PIN.":
        "네 자리 PIN을 바꿔요.",
    "Set a four-digit PIN to turn on parental controls.":
        "보호자 설정을 켜려면 네 자리 PIN을 정하세요.",
    "Locked games need the PIN to start. Hidden games also disappear from Home.":
        "잠긴 게임을 시작하려면 PIN이 필요해요. 숨긴 게임은 홈에도 나오지 않아요.",
    "Games rated above this age need the PIN.":
        "이 나이보다 높은 등급의 게임은 PIN이 필요해요.",
    "Choose whether games with no age rating need the PIN.":
        "연령 등급이 없는 게임에 PIN이 필요한지 정해요.",
    "Hide extra HOME Menu buttons or make them ask for the PIN.":
        "HOME 메뉴의 추가 버튼을 숨기거나 PIN으로 잠가요.",
    "Choose whether opening Settings from Home needs the PIN. This page always needs it.":
        "홈에서 설정을 열 때 PIN이 필요한지 정해요. 이 페이지는 항상 PIN이 필요해요.",
    "Remove the PIN and unlock all games.":
        "PIN을 지우고 모든 게임의 잠금을 풀어요.",
    "Games above your age limit need this PIN. If you forget it, remove parental_pin from sd:/riftwii/settings.txt.":
        "나이 제한을 넘는 게임에는 이 PIN이 필요해요. 잊어버리면 sd:/riftwii/settings.txt에서 parental_pin을 지우세요.",
    "Return to the Wii Menu or turn off the console.":
        "Wii 메뉴로 돌아가거나 본체를 꺼요.",
    "Go to the Homebrew Channel or the Wii Menu, restart, or turn off the console.":
        "Homebrew Channel이나 Wii 메뉴로 가거나, 다시 시작하거나, 본체를 끕니다.",
    "Go to the Homebrew Channel, the Wii Menu or Priiloader, or turn off the console.":
        "Homebrew Channel, Wii 메뉴, Priiloader로 가거나 본체를 끕니다.",
    "Show more settings. You can find them in Search even when this is off.":
        "설정을 더 보여 줘요. 꺼도 검색에서 찾을 수 있어요.",
    "RiftWii couldn't find d2x cIOS. Install it to play Wii games from SD or USB.":
        "RiftWii가 d2x cIOS를 찾지 못했어요. SD나 USB에서 Wii 게임을 하려면 설치하세요.",
    "Play with the mods and settings shown here.":
        "여기에 나온 모드와 설정으로 플레이해요.",
    "The first start makes a copy of {1}. After that, it starts right away.":
        "처음 시작할 때 {1}의 복사본을 만들어요. 다음부터는 바로 시작해요.",
    "Saves to your {1} memory card and backs it up before play.":
        "{1} 메모리 카드에 저장하며 게임 시작 전에 복사본을 만들어요.",
    "Saves to the memory card named {1}.":
        "이름이 {1}인 메모리 카드에 저장해요.",
    "Saves to the shared memory card.":
        "공용 메모리 카드에 저장해요.",
    "Saves to this game's own memory card.":
        "이 게임 전용 메모리 카드에 저장해요.",
    "Remove the side bars, or try removing the top and bottom bars too.":
        "양옆의 검은 띠를 없애거나 위아래의 띠도 없애 볼 수 있어요.",
    "Try this if an imported US or Japanese game has no picture.":
        "미국이나 일본에서 가져온 게임의 화면이 나오지 않으면 켜 보세요.",
    "Turn rumble off for this game only.":
        "이 게임에서만 진동을 꺼요.",
    "Turn Wii Remote sound off for this game only.":
        "이 게임에서만 Wii 리모컨 소리를 꺼요.",
    "Saves a record when the game crashes, for a problem report. Turn it off if the game's own crash screen stops working.":
        "게임이 멈추면 문제 보고를 위한 기록을 저장해요. 게임 자체의 오류 화면이 작동하지 않으면 꺼 주세요.",
    "Lets an imported game use the country names it expects.":
        "다른 지역의 게임이 자신의 지역에 맞는 나라 이름을 쓰게 해요.",
    "Downloads this game's cover.":
        "이 게임의 표지를 내려받아요.",
    "Use another cover if one is available. A cover you added takes priority.":
        "다른 표지가 있으면 써요. 직접 넣은 표지가 먼저 표시돼요.",
    "Pick a cover to keep offline. Back to automatic removes your choice.":
        "오프라인에서도 쓸 표지를 고르세요. 자동으로 돌아가면 고른 표지를 지워요.",
    "Choose which cover and game details to show.":
        "표시할 표지와 게임 정보를 골라요.",
    "Use Fast unless the game needs the original speed. Original speed can freeze some games.":
        "게임에 원래 속도가 필요하지 않으면 빠르게를 쓰세요. 원래 속도에서는 일부 게임이 멈출 수 있어요.",
    "Lets a game use the real card in slot B as slot A (original Wii only).":
        "B 슬롯의 실제 카드를 A 슬롯 카드처럼 써요(초기형 Wii만 가능).",
    "Press A to choose or make a named card. Press Left for other kinds.":
        "A를 눌러 이름 있는 카드를 고르거나 만들어요. 다른 종류는 왼쪽을 누르세요.",
    "480p and 240p are for US and Japanese games. This game keeps its own picture.":
        "480p와 240p는 미국판과 일본판 게임용이에요. 이 게임은 원래 화면을 그대로 써요.",
    "Try 240p for pixel art on an old tube TV. Some games keep their own picture mode.":
        "브라운관 TV에서 도트 그래픽을 볼 때 240p를 써 보세요. 일부 게임은 원래 화면 설정을 써요.",
    "Default uses 480p if the Wii and cable are set up for it. Choose On (480p) to try it anyway.":
        "Wii 설정과 케이블이 지원하면 기본값은 480p예요. 그래도 써 보려면 켜기(480p)를 고르세요.",
    "A sharper, steadier picture on a component cable, even in games without 480p.":
        "컴포넌트 케이블에서 480p가 없는 게임도 더 선명하고 안정된 화면으로 봅니다.",
    "Makes the game fill a widescreen TV, but menus and text still stretch.":
        "게임 화면이 와이드 TV를 채우지만 메뉴와 글자는 늘어나 보여요.",
    "Choose 60 Hz for smoother play if the game and TV support it.":
        "게임과 TV가 지원하면 60 Hz로 더 부드럽게 플레이해요.",
    "Makes quiet games louder. At +6 dB, loud sounds may sound rough.":
        "조용한 게임의 소리를 키워요. +6 dB에서는 큰 소리가 깨질 수 있어요.",
    "Change this game's language without changing the Wii's language.":
        "Wii 언어는 그대로 두고 이 게임의 언어만 바꿔요.",
    "See which buttons to use to play or quit a GameCube game.":
        "게임큐브 게임을 하거나 끝낼 때 쓸 버튼을 봐요.",
    "RiftWii uses memory for {1}.":
        "RiftWii가 메모리를 쓰는 기능은 {1}예요.",
    "If the game crashes or stays black, turn off extras you don't need and try again.":
        "게임이 멈추거나 화면이 검게 나오면 필요 없는 기능을 끄고 다시 해 보세요.",
    "Start like the Wii Menu to skip cheats and other RiftWii features.":
        "Wii 메뉴처럼 치트와 다른 RiftWii 기능 없이 시작해요.",
    "This game can't be played online.":
        "이 게임은 온라인으로 플레이할 수 없어요.",
    "Turn off the mod pack to choose your own online server.":
        "서버를 직접 고르려면 모드 팩을 끄세요.",
    "Restore this game's default options without changing saves, cheats, mods or favorites.":
        "저장, 치트, 모드, 즐겨찾기는 그대로 두고 게임 설정을 기본값으로 돌려요.",
    "Show extra options. Any option you already changed stays visible.":
        "옵션을 더 보여 줘요. 이미 바꾼 옵션은 계속 보여요.",
    "Reset this game's options?":
        "이 게임 설정을 초기화할까요?",
    "This game will use the default settings again. Your saves, save location, cheats, mods and favorite star stay as they are.":
        "게임 설정이 기본값으로 돌아가요. 저장, 저장 위치, 치트, 모드, 즐겨찾기는 그대로예요.",
    "See the game's story, release date and how many can play.":
        "게임 이야기, 출시일, 플레이 인원을 봐요.",
    "Hide the game without deleting it. Find it again in Settings > Home > Show hidden games.":
        "게임을 지우지 않고 숨겨요. 설정 > 홈 > 숨긴 게임 표시에서 다시 찾으세요.",
    "Change the name you see without renaming any files.":
        "파일 이름은 그대로 두고 표시 이름만 바꿔요.",
    "Delete the game files, covers and cheats. On USB, this only works on FAT32 drives.":
        "게임 파일, 표지, 치트를 지워요. USB는 FAT32 드라이브에서만 가능해요.",
    "Delete saves too":
        "저장도 삭제",
    "Your saves stay because you have another copy of this game.":
        "이 게임의 다른 복사본이 있어 저장은 그대로예요.",
    "Only deletes this game's separate saves. Shared cards, named cards, mod saves and Wii saves stay.":
        "이 게임 전용 저장만 지워요. 공용 카드, 이름 있는 카드, 모드 저장과 Wii 저장은 그대로예요.",
    "Delete the game, covers and cheats. Your saves stay unless you choose to delete them too.":
        "게임, 표지, 치트를 지워요. 따로 고르지 않으면 저장은 그대로예요.",
    "This permanently deletes the game files, covers and cheats.":
        "게임 파일, 표지, 치트가 영구적으로 삭제돼요.",
    "Play with the cheats and settings shown here.":
        "여기에 나온 치트와 설정으로 플레이해요.",
    "Press A to choose cheats for this game.":
        "A를 눌러 이 게임의 치트를 골라요.",
    "On Home, press 1 to find your favorites.":
        "홈에서 1을 눌러 즐겨찾기를 찾으세요.",
    "Change the read speed and controls for this game.":
        "이 게임의 읽기 속도와 조작을 바꿔요.",
    "Change the picture, language and other options for this game only.":
        "이 게임의 화면, 언어 같은 설정만 바꿔요.",
    "Press A to see the box up close.":
        "A를 눌러 상자를 크게 봐요.",
    "Press A to spin the disc.":
        "A를 눌러 디스크를 돌려요.",
    "Hold HOME for two seconds to quit a GameCube game (HOME and Minus on a Wii Remote alone). With HOME or buttons, you can also hold L, R, Z and Start on a GameCube controller.":
        "게임큐브 게임을 끝내려면 HOME을 2초 동안 누르세요(Wii 리모컨만 쓰면 HOME과 마이너스). HOME 또는 버튼을 고르면 게임큐브 컨트롤러의 L, R, Z, Start를 길게 눌러도 돼요.",
    "Hold 1 and press HOME to take a picture (hold L and R, then press Down on GameCube). Pictures are saved when RiftWii opens again, but some games and mods don't support this.":
        "1을 누른 채 HOME을 눌러 사진을 찍어요(게임큐브는 L과 R을 누른 채 아래를 누르세요). RiftWii를 다시 열면 저장되지만 일부 게임과 모드에서는 쓸 수 없어요.",
    "Blinks while a game loads or a disc is copied.":
        "게임을 불러오거나 디스크를 복사할 때 깜빡여요.",
    "Choose the card GameCube games use unless you pick another for a game.":
        "게임에서 따로 고르지 않았을 때 쓸 게임큐브 메모리 카드를 정해요.",
    "Keeps the last five copies of each card so you can restore an older save.":
        "카드마다 최근 복사본 다섯 개를 보관해 예전 저장을 복원할 수 있어요.",
    "Remembers what you play so you can find recent games on Home.":
        "플레이 기록을 남겨 홈에서 최근에 한 게임을 찾을 수 있어요.",
    "Starts your last game after five seconds. Press any button to cancel.":
        "5초 뒤 마지막 게임을 시작해요. 아무 버튼이나 눌러 취소하세요.",
    "Show the games you hid. Parental controls still apply.":
        "숨긴 게임을 표시합니다. 자녀 보호 설정은 그대로 적용됩니다.",
    "Open Home on the first page or the page with your last game.":
        "홈에서 첫 페이지나 마지막 게임이 있는 페이지를 열어요.",
    "Choose the order on Home. To move a game in your own order, hold B and press A.":
        "홈의 게임 순서를 정해요. 직접 정한 순서에서는 B를 누른 채 A를 눌러 게임을 옮겨요.",
    "Choose when the menu music fades out as you start a game.":
        "게임을 시작할 때 메뉴 음악이 언제 잦아들지 정해요.",
    "Show the game's box or the steps as it starts. Press any button to see the steps from the box.":
        "게임 시작 중 상자나 실행 과정을 보여 줘요. 상자 화면에서 아무 버튼이나 누르면 실행 과정이 나와요.",
    "Play the game's music when you open its page.":
        "게임 페이지를 열면 그 게임의 음악이 나와요.",
    "Show the disc under the box on the game's page.":
        "게임 페이지의 상자 아래에 디스크를 보여 줘요.",
    "Play music while you use the menu.":
        "메뉴를 쓰는 동안 음악이 나와요.",
    "No music found. Pick a theme with music or add music.ogg to sd:/riftwii.":
        "음악이 없어요. 음악이 있는 테마를 고르거나 sd:/riftwii에 music.ogg를 넣으세요.",
    "Choose a server to play online. NoSSL keeps the game's own server without https. For Custom, set wfc_domain in settings.txt.":
        "온라인으로 플레이할 서버를 골라요. NoSSL은 게임 원래 서버를 https 없이 써요. 사용자 지정을 쓰려면 settings.txt에서 wfc_domain을 설정하세요.",
    "Without https":
        "https 없이",
    "Let RiftWii get files and updates online. Your saved files still work when this is off.":
        "RiftWii가 파일과 업데이트를 내려받게 해요. 꺼도 저장한 파일은 쓸 수 있어요.",
    "Get covers for emulator games instead of adding them yourself.":
        "에뮬레이터 게임의 표지를 직접 넣지 않고 내려받아요.",
    "Get missing covers from SteamGridDB after adding your key.":
        "키를 넣으면 없는 표지를 SteamGridDB에서 내려받아요.",
    "Enter your SteamGridDB key. Only the last four characters are shown.":
        "SteamGridDB 키를 입력하세요. 끝 네 글자만 보여요.",
    "Remove the key without deleting your covers.":
        "표지는 그대로 두고 키를 지워요.",
    "Gets up-to-date names for your games.":
        "게임 이름을 최신 이름으로 바꿔요.",
    "Checks your Wii's internet connection.":
        "Wii가 인터넷에 연결되는지 확인해요.",
    "Browse and download homebrew apps.":
        "홈브루 앱을 찾아 내려받아요.",
    "Downloads the covers Home is missing.":
        "홈에 없는 표지를 받습니다.",
    "Downloads all available 3D covers instead of waiting until you scroll to each game.":
        "게임마다 넘겨 보지 않아도 받을 수 있는 3D 표지를 모두 내려받아요.",
    "Turn rumble on or off for GameCube controllers in games.":
        "게임에서 게임큐브 컨트롤러의 진동을 켜거나 꺼요.",
    "Turn Wii Remote rumble on or off. Each game can have its own setting.":
        "Wii 리모컨 진동을 켜거나 꺼요. 게임마다 따로 설정할 수 있어요.",
    "See which buttons your controllers are pressing.":
        "컨트롤러에서 어떤 버튼이 눌리는지 봐요.",
    "Copy your controller layouts from Nintendont.":
        "Nintendont에서 버튼 배치를 복사해요.",
    "Adjust sticks that drift and triggers that don't reach all the way.":
        "저절로 움직이는 스틱이나 끝까지 눌리지 않는 트리거를 조정해요.",
    "Let games and menus use USB controllers, keyboards and mice.":
        "게임과 메뉴에서 USB 컨트롤러, 키보드, 마우스를 써요.",
    "Use a PIN to lock or hide games by age rating.":
        "연령 등급에 따라 PIN으로 게임을 잠그거나 숨겨요.",
    "Bring your saves over without changing your Nintendont files.":
        "Nintendont 파일을 바꾸지 않고 저장을 가져와요.",
    "Learn how to get started with RiftWii.":
        "RiftWii 사용법을 배워요.",
    "Learn how to set up a USB drive.":
        "USB 드라이브를 준비하는 법을 알아봐요.",
    "See the main changes in this version.":
        "이 버전에서 크게 달라진 점을 봐요.",
    "Some RiftWii features are off for testing. Clear these settings unless you were asked to keep them.":
        "테스트용으로 일부 기능이 꺼져 있어요. 유지해 달라는 부탁을 받지 않았다면 해제하세요.",
    "See who helped make RiftWii and how you can share it.":
        "RiftWii를 만든 사람들과 공유 조건을 봐요.",
    "Restore the default settings without deleting your games, saves or mods.":
        "게임, 저장, 모드를 지우지 않고 기본 설정으로 돌아가요.",
    "Find mod packs shared from a computer when RiftWii looks for games.":
        "게임을 찾을 때 컴퓨터에서 공유한 모드 팩도 찾아요.",
    "Only looks for computers listed in your mod packs.":
        "모드 팩에 적힌 컴퓨터만 찾아요.",
    "Copies all files from shared packs again the next time you start a game.":
        "다음에 게임을 시작할 때 공유 팩의 파일을 모두 다시 복사해요.",
    "Copy a Wii disc to SD or USB so you can play without the disc.":
        "Wii 디스크를 SD나 USB에 복사해 디스크 없이 플레이해요.",
    "Add channels or copy saves and Miis between your Wii and its backup.":
        "채널을 추가하거나 Wii와 복사본 사이에서 저장과 Mii를 복사해요.",
    "Skip SD games but keep using mods, themes and saves from the card.":
        "SD 게임은 건너뛰지만 카드의 모드, 테마, 저장은 계속 써요.",
    "Add more folders where RiftWii looks for games.":
        "RiftWii가 게임을 찾을 폴더를 더해요.",
    "Add a folder where RiftWii looks for mod packs.":
        "RiftWii가 모드 팩을 찾을 폴더를 더해요.",
    "Look for games again and retry missing covers.":
        "게임과 없는 표지를 다시 찾아요.",
    "See which parts of the USB drive RiftWii couldn't read and how to fix them.":
        "RiftWii가 USB 드라이브에서 읽지 못한 부분과 해결 방법을 봐요.",
    "Checks for a newer version of RiftWii.":
        "RiftWii의 새 버전이 있는지 확인해요.",
    "Send details about a problem and get a link you can share.":
        "문제에 관한 정보를 보내고 공유할 링크를 받아요.",
    "Send RiftWii's log to a USB Gecko in slot B so you can read it on a computer.":
        "RiftWii 기록을 슬롯 B의 USB Gecko로 보내 컴퓨터에서 읽을 수 있게 해요.",
    "Use WiiRD to check games for bugs. Pause at start waits for your computer before play begins.":
        "WiiRD로 게임 오류를 살펴봐요. 시작 시 일시 정지를 고르면 컴퓨터의 신호를 기다려요.",
    "Add, update or remove the channel that opens RiftWii from the Wii Menu.":
        "Wii 메뉴에서 RiftWii를 여는 채널을 추가, 업데이트 또는 삭제해요.",
    "RiftWii {1} is out (you have {2}). Update now?":
        "RiftWii {1}이 나왔어요(지금은 {2}). 지금 업데이트할까요?",
    "Skip this update?":
        "이 업데이트를 건너뛸까요?",
    "RiftWii {1} is out. Go to Settings > Online > Check for updates.":
        "RiftWii {1}이 나왔어요. 설정 > 온라인 > 업데이트 확인으로 가세요.",
    "Your music starts when the USB drive is ready.":
        "USB 드라이브가 준비되면 음악이 나와요.",
    "Nothing in {1} played. Press A to pick other music.":
        "{1}에서 재생할 수 있는 곡이 없어요. A를 눌러 다른 음악을 고르세요.",
    "Choose a song, playlist or folder for the menu.":
        "메뉴에서 들을 곡, 재생 목록 또는 폴더를 고르세요.",
    "A test setting sends games back to the Wii Menu. Press A to clear it.":
        "테스트 설정 때문에 Wii 메뉴로 돌아가요. A를 눌러 해제하세요.",
    "Quit from the HOME Menu to return to the Wii Menu.":
        "HOME 메뉴에서 게임을 끝내면 Wii 메뉴로 돌아가요.",
    "Quit from the HOME Menu to return to RiftWii.":
        "HOME 메뉴에서 게임을 끝내면 RiftWii로 돌아가요.",
    "Install the RiftWii channel to return here when you quit a game.":
        "게임을 끝낼 때 여기로 돌아오려면 RiftWii 채널을 설치하세요.",
    "Show the disc on Home. A disc still plays when this is off, and you can turn it back on here.":
        "홈에 디스크를 표시해요. 꺼져 있어도 디스크는 실행되고, 여기서 다시 켤 수 있어요.",
    "Change how games look on your TV.":
        "TV에서 게임 화면이 보이는 방식을 바꿔요.",
    "Choose the language, saves and other settings games use.":
        "게임 언어와 저장 위치 등을 정해요.",
    "Set up your controllers and their buttons.":
        "컨트롤러와 버튼을 설정해요.",
    "Choose what Home shows and how it looks.":
        "홈에 무엇을 어떻게 표시할지 정해요.",
    "Change the menu's look, language and sound.":
        "메뉴의 모양, 언어, 소리를 바꿔요.",
    "Set up downloads, online play and updates.":
        "다운로드, 온라인 플레이, 업데이트를 설정해요.",
    "Find games and mods or copy a Wii disc.":
        "게임과 모드를 찾거나 Wii 디스크를 복사할 수 있어요.",
    "Get help, see what's new or report a problem.":
        "도움말과 새 소식을 보거나 문제를 신고할 수 있어요.",
    "Download homebrew apps.":
        "홈브루 앱을 내려받아요.",
    "Test USB controllers":
        "USB 컨트롤러 테스트",
    "Calibrate GameCube pads":
        "게임큐브 패드 보정",
    "Auto-start last game":
        "마지막 게임 자동 시작",
    "Hide Home clock":
        "홈 시계 숨기기",
    "Game page music":
        "게임 페이지 음악",
    "USB drive issues":
        "USB 드라이브 문제",
    "Update game names":
        "게임 이름 업데이트",
    "Test network":
        "연결 테스트",
    "Check for updates":
        "업데이트 확인",
    "RiftWii channel":
        "RiftWii 채널",
    "Choose the settings your emulators start with.":
        "에뮬레이터의 기본 설정을 골라요.",
    "Choose a menu language or use the Wii's setting.":
        "메뉴 언어를 고르거나 Wii 설정을 사용해요.",
    "Softens flicker. Turn it off for a sharper picture.":
        "깜빡임을 줄여요. 더 또렷하게 보려면 끄세요.",
    "Choose 4:3 or widescreen for games that can switch.":
        "지원하는 게임에서 4:3 또는 와이드 화면을 골라요.",
    "Choose the game's language. Some games won't start in one they don't have.":
        "게임 언어를 고릅니다. 없는 언어로는 시작되지 않는 게임도 있습니다.",
    "Choose a game cIOS or let RiftWii pick one that works.":
        "게임용 cIOS를 고르거나 RiftWii가 맞는 것을 찾게 해요.",
    "Show Wii channels that aren't games on Home too.":
        "게임이 아닌 Wii 채널도 홈에 표시해요.",
    "Choose how round the channel tiles are or use the theme's shape.":
        "채널 타일의 모서리를 정하거나 테마 모양을 써요.",
    "Put a white background behind channel banners.":
        "채널 배너 뒤에 흰 배경을 넣어요.",
    "Roomy makes Names and Channels tiles smaller and farther apart.":
        "넓게를 고르면 이름과 채널 타일이 작아지고 간격이 넓어져요.",
    "Point at a page edge and press A to open that page.":
        "옆 페이지를 가리키고 A를 누르면 열려요.",
    "Match the menu to your TV so pictures keep their shape.":
        "사진이 찌그러지지 않도록 메뉴를 TV에 맞춰요.",
    "Make the menu smaller if your TV cuts off the edges.":
        "TV에서 가장자리가 잘리면 메뉴를 줄이세요.",
    "Change the menu's colors and pictures.":
        "메뉴의 색과 그림을 바꿔요.",
    "Preview and download themes made by other players.":
        "다른 플레이어가 만든 테마를 미리 보고 내려받아요.",
    "Turn on Downloads in Settings > Online first.":
        "먼저 설정 > 온라인에서 다운로드를 켜세요.",
    "Choose a 12-hour or 24-hour clock for Home.":
        "홈 시계를 12시간제나 24시간제로 표시해요.",
    "Use RiftWii's letters or the Wii Menu's.":
        "RiftWii 또는 Wii 메뉴의 글꼴을 써요.",
    "Use Wii Menu sounds if your theme has none.":
        "테마에 효과음이 없으면 Wii 메뉴 소리를 써요.",
    "Use Wii Menu music if your theme has none.":
        "테마에 음악이 없으면 Wii 메뉴 음악을 써요.",
    "Quiet makes the pointer click softer.":
        "조용하게를 고르면 포인터 소리가 작아져요.",
})
FR.update({
    "Choose where Wii games save unless a game uses its own setting.":
        "Choisissez où les jeux Wii sauvegardent, sauf si un jeu a son propre réglage.",
    "Choose which drive holds the Wii copy, or use USB Loader GX's copy.":
        "Choisissez le lecteur où se trouve la copie de la Wii ou utilisez celle d’USB Loader GX.",
    "Keep just saves, or use Wii settings and Miis too if you have a full copy.":
        "Gardez seulement les sauvegardes ou utilisez aussi les réglages Wii et les Mii si vous avez une copie complète.",
    "Leave the adapter off.":
        "Laisse l’adaptateur désactivé.",
    "This can freeze a Wii U when starting a game from SD or USB. Use Automatic for normal play.":
        "La Wii U peut se bloquer au lancement d’un jeu depuis une carte SD ou un lecteur USB. Pour jouer, utilisez le mode automatique.",
    "Lets you plug in the adapter after a game starts. Requires IOS 58 or d2x cIOS.":
        "Permet de brancher l’adaptateur après le lancement du jeu. Nécessite IOS 58 ou d2x cIOS.",
    "Plug in the adapter before play to use GameCube controllers in free ports. Requires IOS 58 or d2x cIOS.":
        "Branchez l’adaptateur avant de jouer pour utiliser des manettes GameCube sur les ports libres. Nécessite IOS 58 ou d2x cIOS.",
    "To see your RiiTag, set riitag_id to your Discord user ID in sd:/riftwii/settings.txt.":
        "Pour voir votre RiiTag, ajoutez votre identifiant Discord à riitag_id dans sd:/riftwii/settings.txt.",
    "See the game you last played on your RiiTag.":
        "Voyez votre dernier jeu sur votre RiiTag.",
    "Your Wii U may freeze":
        "Votre Wii U peut se bloquer",
    "The adapter can freeze your Wii U when you start a game from SD or USB. If it freezes, hold the power button to turn the console off.":
        "L’adaptateur peut bloquer la Wii U au lancement d’un jeu depuis une carte SD ou un lecteur USB. Si elle se bloque, maintenez le bouton d’alimentation pour l’éteindre.",
    "Turn on anyway":
        "Activer quand même",
    "Turn this on only to test the adapter. You can switch back to Automatic here at any time.":
        "Activez cette option seulement pour tester l’adaptateur. Vous pouvez revenir au mode automatique ici à tout moment.",
    "Keep current":
        "Ne rien changer",
    "RiftWii will reset and restart. Your per-game settings, favorites, play history, mods and parental controls stay as they are.":
        "RiftWii rétablit ses réglages et redémarre. Les réglages par jeu, favoris, parties récentes, mods et le contrôle parental ne changent pas.",
    "Default settings restored.":
        "Les réglages par défaut sont rétablis.",
    "Show games from the SD card on Home.":
        "Affiche à l’accueil les jeux de la carte SD.",
    "Checking for updates...":
        "Recherche de mises à jour...",
    "RiftWii will close while you add, update or remove its Wii Menu channel. It opens again when you're done.":
        "RiftWii se ferme pendant l’ajout, la mise à jour ou le retrait de sa chaîne Wii. Il se rouvre ensuite.",
    "Show only GameCube games from USB because SD game search is off.":
        "Affiche seulement les jeux GameCube sur USB, car la recherche sur SD est désactivée.",
    "Show only GameCube games from SD and USB.":
        "Affiche seulement les jeux GameCube sur SD et USB.",
    "Show all your games, or only the ones on one drive or on the Wii itself.":
        "Affiche tous vos jeux, ou seulement ceux d’un support ou de la Wii elle-même.",
    "Show the front cover of each game.":
        "Affiche le devant de chaque jaquette.",
    "Show 3D game boxes on a turning wheel.":
        "Dispose les boîtes 3D des jeux sur une roue qui tourne.",
    "Fan out the game boxes.":
        "Dispose les boîtes des jeux en éventail.",
    "Line up the game boxes on a shelf.":
        "Aligne les boîtes des jeux sur une étagère.",
    "Show moving game icons like the Wii Menu.":
        "Affiche des icônes de jeu animées comme dans le menu Wii.",
    "List games by name without pictures.":
        "Affiche les noms des jeux sans image.",
    "This game uses the card in slot B as slot A, not the SD card.":
        "Ce jeu utilise la carte du port B comme si elle était en A, pas la carte SD.",
    "This game saves to the card in slot A, not the SD card.":
        "Ce jeu sauvegarde sur la carte du port A, pas sur la carte SD.",
    "The card is full. Make room on the Memory Card page or use a different card to save.":
        "La carte est pleine. Libérez de la place sur la page Carte mémoire ou prenez une autre carte pour sauvegarder.",
    "The card is full. Free up space on the Memory Card page before you play.":
        "La carte est pleine. Libérez de la place sur la page Carte mémoire avant de jouer.",
    "CTGP Revolution only plays offline here.":
        "Ici, CTGP Revolution se joue seulement hors ligne.",
    "CTGP Revolution starts from its own channel.":
        "CTGP Revolution se lance depuis sa propre chaîne.",
    "Choose four digits that are hard to guess.":
        "Choisissez quatre chiffres difficiles à deviner.",
    "Enter the same four digits.":
        "Saisissez les mêmes quatre chiffres.",
    "The two PINs didn't match.":
        "Les deux codes PIN ne correspondent pas.",
    "Change the four-digit PIN.":
        "Changez le code PIN à quatre chiffres.",
    "Set a four-digit PIN to turn on parental controls.":
        "Choisissez un code PIN à quatre chiffres pour activer le contrôle parental.",
    "Locked games need the PIN to start. Hidden games also disappear from Home.":
        "Les jeux bloqués demandent le code PIN. Les jeux masqués disparaissent aussi de l’accueil.",
    "Games rated above this age need the PIN.":
        "Les jeux conseillés au-delà de cet âge demandent le code PIN.",
    "Choose whether games with no age rating need the PIN.":
        "Choisissez si les jeux sans âge conseillé demandent le code PIN.",
    "Hide extra HOME Menu buttons or make them ask for the PIN.":
        "Masquez les boutons en plus du menu HOME ou protégez-les par un code PIN.",
    "Choose whether opening Settings from Home needs the PIN. This page always needs it.":
        "Choisissez si les paramètres demandent le code PIN depuis l’accueil. Cette page le demande toujours.",
    "Remove the PIN and unlock all games.":
        "Retirez le code PIN et débloquez tous les jeux.",
    "Games above your age limit need this PIN. If you forget it, remove parental_pin from sd:/riftwii/settings.txt.":
        "Les jeux au-delà de l’âge choisi demandent ce code PIN. Si vous l’oubliez, retirez parental_pin dans sd:/riftwii/settings.txt.",
    "Return to the Wii Menu or turn off the console.":
        "Revenez au menu Wii ou éteignez la console.",
    "Go to the Homebrew Channel or the Wii Menu, restart, or turn off the console.":
        "Allez sur la Chaîne Homebrew ou le Menu Wii, redémarrez ou éteignez la console.",
    "Go to the Homebrew Channel, the Wii Menu or Priiloader, or turn off the console.":
        "Allez sur la Chaîne Homebrew, le Menu Wii ou Priiloader, ou éteignez la console.",
    "Show more settings. You can find them in Search even when this is off.":
        "Affiche plus de réglages. Vous pouvez les trouver avec la recherche même si cette option est coupée.",
    "RiftWii couldn't find d2x cIOS. Install it to play Wii games from SD or USB.":
        "RiftWii n’a pas trouvé d2x cIOS. Installez-le pour jouer aux jeux Wii depuis une carte SD ou un lecteur USB.",
    "Play with the mods and settings shown here.":
        "Jouez avec les mods et réglages affichés ici.",
    "The first start makes a copy of {1}. After that, it starts right away.":
        "Au premier lancement, une copie de {1} est créée. Ensuite, le jeu démarre tout de suite.",
    "Saves to your {1} memory card and backs it up before play.":
        "Utilise votre carte mémoire {1} et en fait une copie avant de jouer.",
    "Saves to the memory card named {1}.":
        "Utilise la carte mémoire nommée {1}.",
    "Saves to the shared memory card.":
        "Utilise la carte mémoire partagée.",
    "Saves to this game's own memory card.":
        "Utilise la carte mémoire de ce jeu.",
    "Remove the side bars, or try removing the top and bottom bars too.":
        "Retirez les bandes sur les côtés ou essayez aussi de retirer celles du haut et du bas.",
    "Try this if an imported US or Japanese game has no picture.":
        "Essayez cette option si un jeu importé des États-Unis ou du Japon n’affiche pas d’image.",
    "Turn rumble off for this game only.":
        "Coupez les vibrations pour ce jeu seulement.",
    "Turn Wii Remote sound off for this game only.":
        "Coupez le son de la télécommande Wii pour ce jeu seulement.",
    "Saves a record when the game crashes, for a problem report. Turn it off if the game's own crash screen stops working.":
        "Enregistre les plantages du jeu pour signaler un problème. Désactivez cette option si l’écran d’erreur du jeu ne fonctionne plus.",
    "Lets an imported game use the country names it expects.":
        "Permet à un jeu importé d’utiliser les noms de pays qu’il attend.",
    "Downloads this game's cover.":
        "Télécharge la jaquette de ce jeu.",
    "Use another cover if one is available. A cover you added takes priority.":
        "Utilisez une autre jaquette si elle existe. Une jaquette que vous avez ajoutée reste prioritaire.",
    "Pick a cover to keep offline. Back to automatic removes your choice.":
        "Choisissez une jaquette à garder hors ligne. Le retour en mode automatique retire votre choix.",
    "Choose which cover and game details to show.":
        "Choisissez la jaquette et les infos du jeu à afficher.",
    "Use Fast unless the game needs the original speed. Original speed can freeze some games.":
        "Choisissez Rapide sauf si le jeu exige la vitesse d’origine. Celle-ci peut bloquer certains jeux.",
    "Lets a game use the real card in slot B as slot A (original Wii only).":
        "Utilise la vraie carte du port B comme si elle était en A (Wii d’origine seulement).",
    "Press A to choose or make a named card. Press Left for other kinds.":
        "Appuyez sur A pour choisir ou créer une carte nommée. Appuyez à gauche pour les autres types.",
    "480p and 240p are for US and Japanese games. This game keeps its own picture.":
        "Le 480p et le 240p sont pour les jeux américains et japonais. Ce jeu garde sa propre image.",
    "Try 240p for pixel art on an old tube TV. Some games keep their own picture mode.":
        "Essayez le 240p pour les jeux en pixel art sur un téléviseur à tube. Certains jeux gardent leur mode d’affichage.",
    "Default uses 480p if the Wii and cable are set up for it. Choose On (480p) to try it anyway.":
        "Par défaut, le 480p s’utilise si la Wii et le câble le permettent. Choisissez Activé (480p) pour l’essayer quand même.",
    "A sharper, steadier picture on a component cable, even in games without 480p.":
        "Une image plus nette et plus stable avec un câble composante, même dans les jeux sans 480p.",
    "Makes the game fill a widescreen TV, but menus and text still stretch.":
        "Remplit l’écran large, mais les menus et le texte restent étirés.",
    "Choose 60 Hz for smoother play if the game and TV support it.":
        "Choisissez le 60 Hz pour un jeu plus fluide si le jeu et la télé le permettent.",
    "Makes quiet games louder. At +6 dB, loud sounds may sound rough.":
        "Monte le volume des jeux trop silencieux. À +6 dB, les sons forts peuvent saturer.",
    "Change this game's language without changing the Wii's language.":
        "Changez la langue de ce jeu sans changer celle de la Wii.",
    "See which buttons to use to play or quit a GameCube game.":
        "Voyez quels boutons utiliser pour jouer ou quitter un jeu GameCube.",
    "RiftWii uses memory for {1}.":
        "RiftWii utilise de la mémoire pour {1}.",
    "If the game crashes or stays black, turn off extras you don't need and try again.":
        "Si le jeu plante ou reste sur un écran noir, coupez les options inutiles et réessayez.",
    "Start like the Wii Menu to skip cheats and other RiftWii features.":
        "Lancez le jeu comme depuis le menu Wii, sans codes de triche ni autres fonctions de RiftWii.",
    "This game can't be played online.":
        "Ce jeu ne se joue pas en ligne.",
    "Turn off the mod pack to choose your own online server.":
        "Désactivez le pack de mods pour choisir votre serveur.",
    "Restore this game's default options without changing saves, cheats, mods or favorites.":
        "Rétablit les options du jeu sans modifier les sauvegardes, codes de triche, mods ou favoris.",
    "Show extra options. Any option you already changed stays visible.":
        "Affiche plus d’options. Celles que vous avez modifiées restent visibles.",
    "Reset this game's options?":
        "Réinitialiser les options du jeu ?",
    "This game will use the default settings again. Your saves, save location, cheats, mods and favorite star stay as they are.":
        "Le jeu retrouve les réglages par défaut. Vos sauvegardes, leur emplacement, les codes de triche, les mods et le favori ne changent pas.",
    "See the game's story, release date and how many can play.":
        "Découvrez l’histoire du jeu, sa date de sortie et le nombre de joueurs.",
    "Hide the game without deleting it. Find it again in Settings > Home > Show hidden games.":
        "Masquez le jeu sans l’effacer. Retrouvez-le dans Paramètres > Accueil > Afficher les jeux masqués.",
    "Change the name you see without renaming any files.":
        "Changez le nom affiché sans renommer les fichiers.",
    "Delete the game files, covers and cheats. On USB, this only works on FAT32 drives.":
        "Effacez les fichiers du jeu, ses jaquettes et ses codes de triche. Sur USB, seul le format FAT32 le permet.",
    "Delete saves too":
        "Effacer aussi les sauvegardes",
    "Your saves stay because you have another copy of this game.":
        "Vos sauvegardes restent car vous avez une autre copie du jeu.",
    "Only deletes this game's separate saves. Shared cards, named cards, mod saves and Wii saves stay.":
        "Efface seulement les sauvegardes séparées de ce jeu. Les cartes partagées ou nommées et les sauvegardes de mods ou de la Wii restent.",
    "Delete the game, covers and cheats. Your saves stay unless you choose to delete them too.":
        "Effacez le jeu, ses jaquettes et ses codes de triche. Vos sauvegardes restent sauf si vous choisissez aussi de les effacer.",
    "This permanently deletes the game files, covers and cheats.":
        "Les fichiers du jeu, ses jaquettes et ses codes de triche seront effacés pour de bon.",
    "Play with the cheats and settings shown here.":
        "Jouez avec les codes de triche et réglages affichés ici.",
    "Press A to choose cheats for this game.":
        "Appuyez sur A pour choisir les codes de triche du jeu.",
    "On Home, press 1 to find your favorites.":
        "À l’accueil, appuyez sur 1 pour retrouver vos favoris.",
    "Change the read speed and controls for this game.":
        "Réglez la vitesse de lecture et les commandes de ce jeu.",
    "Change the picture, language and other options for this game only.":
        "Réglez l’image, la langue et les autres options de ce jeu seulement.",
    "Press A to see the box up close.":
        "Appuyez sur A pour agrandir la boîte.",
    "Press A to spin the disc.":
        "Appuyez sur A pour faire tourner le disque.",
    "Hold HOME for two seconds to quit a GameCube game (HOME and Minus on a Wii Remote alone). With HOME or buttons, you can also hold L, R, Z and Start on a GameCube controller.":
        "Maintenez HOME deux secondes pour quitter un jeu GameCube (HOME et Moins avec la télécommande Wii seule). Avec HOME ou boutons, vous pouvez aussi maintenir L, R, Z et Start sur une manette GameCube.",
    "Hold 1 and press HOME to take a picture (hold L and R, then press Down on GameCube). Pictures are saved when RiftWii opens again, but some games and mods don't support this.":
        "Maintenez 1 et appuyez sur HOME pour prendre une photo (sur GameCube, maintenez L et R puis appuyez sur Bas). Les photos sont enregistrées à la réouverture de RiftWii, mais certains jeux et mods ne le permettent pas.",
    "Blinks while a game loads or a disc is copied.":
        "Clignote pendant le chargement d’un jeu ou la copie d’un disque.",
    "Choose the card GameCube games use unless you pick another for a game.":
        "Choisissez la carte utilisée par les jeux GameCube, sauf si vous en choisissez une autre pour un jeu.",
    "Keeps the last five copies of each card so you can restore an older save.":
        "Garde les cinq dernières copies de chaque carte pour retrouver une ancienne sauvegarde.",
    "Remembers what you play so you can find recent games on Home.":
        "Retient les jeux lancés pour les retrouver à l’accueil.",
    "Starts your last game after five seconds. Press any button to cancel.":
        "Lance le dernier jeu après cinq secondes. Appuyez sur n’importe quel bouton pour annuler.",
    "Show the games you hid. Parental controls still apply.":
        "Affiche les jeux que vous avez cachés. Le contrôle parental reste actif.",
    "Open Home on the first page or the page with your last game.":
        "Ouvrez l’accueil sur la première page ou sur celle du dernier jeu.",
    "Choose the order on Home. To move a game in your own order, hold B and press A.":
        "Choisissez l’ordre des jeux à l’accueil. Dans votre ordre, maintenez B et appuyez sur A pour déplacer un jeu.",
    "Choose when the menu music fades out as you start a game.":
        "Choisissez quand la musique du menu s’arrête au lancement d’un jeu.",
    "Show the game's box or the steps as it starts. Press any button to see the steps from the box.":
        "Affiche la boîte du jeu ou les étapes du lancement. Depuis la boîte, appuyez sur n’importe quel bouton pour voir les étapes.",
    "Play the game's music when you open its page.":
        "Joue la musique du jeu à l’ouverture de sa page.",
    "Show the disc under the box on the game's page.":
        "Affiche le disque sous la boîte sur la page du jeu.",
    "Play music while you use the menu.":
        "Joue de la musique pendant que vous utilisez le menu.",
    "No music found. Pick a theme with music or add music.ogg to sd:/riftwii.":
        "Aucune musique trouvée. Choisissez un thème avec de la musique ou mettez music.ogg dans sd:/riftwii.",
    "Choose a server to play online. NoSSL keeps the game's own server without https. For Custom, set wfc_domain in settings.txt.":
        "Choisissez un serveur pour jouer en ligne. NoSSL garde le serveur du jeu, sans https. Pour utiliser le vôtre, réglez wfc_domain dans settings.txt.",
    "Without https":
        "Sans https",
    "Let RiftWii get files and updates online. Your saved files still work when this is off.":
        "Autorise RiftWii à télécharger des fichiers et des mises à jour. Les fichiers déjà enregistrés restent utilisables.",
    "Get covers for emulator games instead of adding them yourself.":
        "Télécharge les jaquettes des jeux émulés sans les ajouter à la main.",
    "Get missing covers from SteamGridDB after adding your key.":
        "Récupère les jaquettes manquantes sur SteamGridDB après l’ajout de votre clé.",
    "Enter your SteamGridDB key. Only the last four characters are shown.":
        "Saisissez votre clé SteamGridDB. Seuls les quatre derniers caractères s’affichent.",
    "Remove the key without deleting your covers.":
        "Supprimez la clé sans effacer vos jaquettes.",
    "Gets up-to-date names for your games.":
        "Récupère les noms à jour de vos jeux.",
    "Checks your Wii's internet connection.":
        "Vérifie la connexion Internet de votre Wii.",
    "Browse and download homebrew apps.":
        "Parcourez et téléchargez des applis homebrew.",
    "Downloads the covers Home is missing.":
        "Télécharge les jaquettes qui manquent à l'Accueil.",
    "Downloads all available 3D covers instead of waiting until you scroll to each game.":
        "Télécharge toutes les jaquettes 3D disponibles sans attendre que vous passiez sur chaque jeu.",
    "Turn rumble on or off for GameCube controllers in games.":
        "Activez ou coupez les vibrations des manettes GameCube en jeu.",
    "Turn Wii Remote rumble on or off. Each game can have its own setting.":
        "Activez ou coupez les vibrations de la télécommande Wii. Chaque jeu peut avoir son propre réglage.",
    "See which buttons your controllers are pressing.":
        "Voyez quels boutons de vos manettes sont enfoncés.",
    "Copy your controller layouts from Nintendont.":
        "Copiez les réglages de vos boutons depuis Nintendont.",
    "Adjust sticks that drift and triggers that don't reach all the way.":
        "Réglez les sticks qui bougent tout seuls et les gâchettes qui ne vont pas au bout.",
    "Let games and menus use USB controllers, keyboards and mice.":
        "Utilisez des manettes, claviers et souris USB dans les jeux et les menus.",
    "Use a PIN to lock or hide games by age rating.":
        "Utilisez un code PIN pour bloquer ou masquer les jeux selon l’âge conseillé.",
    "Bring your saves over without changing your Nintendont files.":
        "Récupérez vos sauvegardes sans modifier les fichiers de Nintendont.",
    "Learn how to get started with RiftWii.":
        "Apprenez à utiliser RiftWii.",
    "Learn how to set up a USB drive.":
        "Apprenez à préparer un lecteur USB.",
    "See the main changes in this version.":
        "Voyez les principaux changements de cette version.",
    "Some RiftWii features are off for testing. Clear these settings unless you were asked to keep them.":
        "Certaines fonctions sont coupées pour un test. Effacez ces réglages sauf si on vous a demandé de les garder.",
    "See who helped make RiftWii and how you can share it.":
        "Voyez qui a contribué à RiftWii et comment vous pouvez le partager.",
    "Restore the default settings without deleting your games, saves or mods.":
        "Rétablit les réglages par défaut sans effacer vos jeux, sauvegardes ni mods.",
    "Find mod packs shared from a computer when RiftWii looks for games.":
        "Cherche les packs de mods partagés par un ordinateur en même temps que vos jeux.",
    "Only looks for computers listed in your mod packs.":
        "Ne cherche que les ordinateurs indiqués dans vos packs de mods.",
    "Copies all files from shared packs again the next time you start a game.":
        "Recopie tous les fichiers des packs partagés au prochain lancement d’un jeu.",
    "Copy a Wii disc to SD or USB so you can play without the disc.":
        "Copiez un disque Wii sur SD ou USB pour jouer sans le disque.",
    "Add channels or copy saves and Miis between your Wii and its backup.":
        "Ajoutez des chaînes ou copiez des sauvegardes et des Mii entre votre Wii et sa copie.",
    "Skip SD games but keep using mods, themes and saves from the card.":
        "Ignore les jeux sur SD, mais continue d’utiliser les mods, thèmes et sauvegardes de la carte.",
    "Add more folders where RiftWii looks for games.":
        "Ajoutez d’autres dossiers où RiftWii cherchera des jeux.",
    "Add a folder where RiftWii looks for mod packs.":
        "Ajoutez un dossier où RiftWii cherchera des packs de mods.",
    "Look for games again and retry missing covers.":
        "Relance la recherche des jeux et des jaquettes manquantes.",
    "See which parts of the USB drive RiftWii couldn't read and how to fix them.":
        "Voyez quelles parties du lecteur USB RiftWii n’a pas pu lire et comment y remédier.",
    "Checks for a newer version of RiftWii.":
        "Vérifie si une nouvelle version de RiftWii est disponible.",
    "Send details about a problem and get a link you can share.":
        "Envoyez les détails d’un problème et recevez un lien à partager.",
    "Send RiftWii's log to a USB Gecko in slot B so you can read it on a computer.":
        "Envoie le journal de RiftWii à un USB Gecko en port B pour le lire sur un ordinateur.",
    "Use WiiRD to check games for bugs. Pause at start waits for your computer before play begins.":
        "Utilisez WiiRD pour repérer des bugs. Pause au démarrage attend le signal de votre ordinateur avant de jouer.",
    "Add, update or remove the channel that opens RiftWii from the Wii Menu.":
        "Ajoutez, mettez à jour ou retirez la chaîne qui ouvre RiftWii depuis le menu Wii.",
    "RiftWii {1} is out (you have {2}). Update now?":
        "RiftWii {1} est disponible (vous avez la {2}). Mettre à jour maintenant ?",
    "Skip this update?":
        "Ignorer cette mise à jour ?",
    "RiftWii {1} is out. Go to Settings > Online > Check for updates.":
        "RiftWii {1} est sorti. Allez dans Paramètres > En ligne > Vérifier les mises à jour.",
    "Your music starts when the USB drive is ready.":
        "Votre musique démarrera quand le lecteur USB sera prêt.",
    "Nothing in {1} played. Press A to pick other music.":
        "Impossible de lire la musique de {1}. Appuyez sur A pour en choisir une autre.",
    "Choose a song, playlist or folder for the menu.":
        "Choisissez un morceau, une liste ou un dossier pour le menu.",
    "A test setting sends games back to the Wii Menu. Press A to clear it.":
        "Une option de test force le retour au menu Wii. Appuyez sur A pour la désactiver.",
    "Quit from the HOME Menu to return to the Wii Menu.":
        "Quittez le jeu depuis le menu HOME pour revenir au menu Wii.",
    "Quit from the HOME Menu to return to RiftWii.":
        "Quittez le jeu depuis le menu HOME pour revenir à RiftWii.",
    "Install the RiftWii channel to return here when you quit a game.":
        "Installez la chaîne RiftWii pour revenir ici en quittant un jeu.",
    "Show the disc on Home. A disc still plays when this is off, and you can turn it back on here.":
        "Affiche le disque à l’accueil. Un disque se lance même si c’est désactivé, et vous pouvez le réactiver ici.",
    "Change how games look on your TV.":
        "Réglez l’image des jeux sur votre télé.",
    "Choose the language, saves and other settings games use.":
        "Choisissez la langue, les sauvegardes et les autres réglages des jeux.",
    "Set up your controllers and their buttons.":
        "Réglez vos manettes et leurs boutons.",
    "Choose what Home shows and how it looks.":
        "Choisissez ce que l’accueil affiche et son apparence.",
    "Change the menu's look, language and sound.":
        "Changez l’apparence, la langue et les sons du menu.",
    "Set up downloads, online play and updates.":
        "Réglez les téléchargements, le jeu en ligne et les mises à jour.",
    "Find games and mods or copy a Wii disc.":
        "Trouvez des jeux et des mods ou copiez un disque Wii.",
    "Get help, see what's new or report a problem.":
        "Consultez l’aide et les nouveautés ou signalez un problème.",
    "Download homebrew apps.":
        "Téléchargez des applis homebrew.",
    "Test USB controllers":
        "Tester les manettes USB",
    "Calibrate GameCube pads":
        "Calibrer les manettes GC",
    "Auto-start last game":
        "Relancer le dernier jeu",
    "Hide Home clock":
        "Masquer l’horloge",
    "Game page music":
        "Musique des pages de jeu",
    "USB drive issues":
        "Problèmes du lecteur USB",
    "Update game names":
        "Mettre à jour les noms",
    "Test network":
        "Tester la connexion",
    "Check for updates":
        "Vérifier les mises à jour",
    "RiftWii channel":
        "Chaîne RiftWii",
    "Choose the settings your emulators start with.":
        "Choisissez les réglages de départ de vos émulateurs.",
    "Choose a menu language or use the Wii's setting.":
        "Choisissez la langue du menu ou gardez celle de la Wii.",
    "Softens flicker. Turn it off for a sharper picture.":
        "Réduit le scintillement. Désactivez le filtre pour une image plus nette.",
    "Choose 4:3 or widescreen for games that can switch.":
        "Choisissez le 4:3 ou l’écran large pour les jeux compatibles.",
    "Choose the game's language. Some games won't start in one they don't have.":
        "Choisissez la langue du jeu. Certains jeux ne démarrent pas dans une langue qu'ils n'ont pas.",
    "Choose a game cIOS or let RiftWii pick one that works.":
        "Choisissez le cIOS du jeu ou laissez RiftWii en trouver un qui fonctionne.",
    "Show Wii channels that aren't games on Home too.":
        "Affiche aussi à l’accueil les chaînes Wii qui ne sont pas des jeux.",
    "Choose how round the channel tiles are or use the theme's shape.":
        "Choisissez l’arrondi des chaînes ou gardez la forme du thème.",
    "Put a white background behind channel banners.":
        "Ajoute un fond blanc derrière les bannières des chaînes.",
    "Roomy makes Names and Channels tiles smaller and farther apart.":
        "Le mode Aéré réduit les cases des noms et des chaînes et les éloigne.",
    "Point at a page edge and press A to open that page.":
        "Pointez le bord d’une autre page et appuyez sur A pour l’ouvrir.",
    "Match the menu to your TV so pictures keep their shape.":
        "Adapte le menu à votre télé pour ne pas déformer les images.",
    "Make the menu smaller if your TV cuts off the edges.":
        "Réduisez le menu si votre télé en coupe les bords.",
    "Change the menu's colors and pictures.":
        "Changez les couleurs et les images du menu.",
    "Preview and download themes made by other players.":
        "Prévisualisez et téléchargez des thèmes créés par d’autres joueurs.",
    "Turn on Downloads in Settings > Online first.":
        "Activez d’abord Téléchargements dans Paramètres > En ligne.",
    "Choose a 12-hour or 24-hour clock for Home.":
        "Choisissez une horloge sur 12 ou 24 heures pour l’accueil.",
    "Use RiftWii's letters or the Wii Menu's.":
        "Utilisez la police de RiftWii ou celle du menu Wii.",
    "Use Wii Menu sounds if your theme has none.":
        "Utilise les sons du menu Wii si le thème n’en a pas.",
    "Use Wii Menu music if your theme has none.":
        "Utilise la musique du menu Wii si le thème n’en a pas.",
    "Quiet makes the pointer click softer.":
        "Le mode Discret adoucit le clic du pointeur.",
})

# Network-share libraries, shown with the other third-party credits.
T.update({
    "usmb2 by Ronnie Sahlberg (MIT), unfs4 by Ronnie Sahlberg (BSD-2-Clause).": (
        "usmb2 de Ronnie Sahlberg (MIT), unfs4 de Ronnie Sahlberg (BSD-2-Clause).",
        "usmb2：Ronnie Sahlberg (MIT)、unfs4：Ronnie Sahlberg (BSD-2-Clause)。",
        "usmb2 de Ronnie Sahlberg (MIT), unfs4 de Ronnie Sahlberg (BSD-2-Clause).",
        "usmb2 di Ronnie Sahlberg (MIT), unfs4 di Ronnie Sahlberg (BSD-2-Clause).",
    ),
    "RSA Data Security, Inc. MD4 Message-Digest Algorithm; MD5 derived from the RSA Data Security, Inc. MD5 Message-Digest Algorithm.": (
        "RSA Data Security, Inc. MD4 Message-Digest Algorithm; MD5 derivado de RSA Data Security, Inc. MD5 Message-Digest Algorithm.",
        "RSA Data Security, Inc. MD4 Message-Digest Algorithm。MD5 は RSA Data Security, Inc. MD5 Message-Digest Algorithm に基づきます。",
        "RSA Data Security, Inc. MD4 Message-Digest Algorithm; MD5 derivado de RSA Data Security, Inc. MD5 Message-Digest Algorithm.",
        "RSA Data Security, Inc. MD4 Message-Digest Algorithm; MD5 derivato da RSA Data Security, Inc. MD5 Message-Digest Algorithm.",
    ),
})
KO.update({
    "usmb2 by Ronnie Sahlberg (MIT), unfs4 by Ronnie Sahlberg (BSD-2-Clause).":
        "usmb2: Ronnie Sahlberg (MIT), unfs4: Ronnie Sahlberg (BSD-2-Clause).",
    "RSA Data Security, Inc. MD4 Message-Digest Algorithm; MD5 derived from the RSA Data Security, Inc. MD5 Message-Digest Algorithm.":
        "RSA Data Security, Inc. MD4 Message-Digest Algorithm. MD5는 RSA Data Security, Inc. MD5 Message-Digest Algorithm에 기반합니다.",
})
FR.update({
    "usmb2 by Ronnie Sahlberg (MIT), unfs4 by Ronnie Sahlberg (BSD-2-Clause).":
        "usmb2 par Ronnie Sahlberg (MIT), unfs4 par Ronnie Sahlberg (BSD-2-Clause).",
    "RSA Data Security, Inc. MD4 Message-Digest Algorithm; MD5 derived from the RSA Data Security, Inc. MD5 Message-Digest Algorithm.":
        "RSA Data Security, Inc. MD4 Message-Digest Algorithm ; MD5 dérivé de RSA Data Security, Inc. MD5 Message-Digest Algorithm.",
})

T.update({
    "NET": ("RED", "ネット", "REDE", "RETE"),
    "Network share": ("Carpeta de red", "ネットワーク共有", "Pasta de rede", "Cartella di rete"),
    "Some network shares could not be read. See session.log for details.": (
        "No se pudieron leer algunas carpetas de red. Consulta session.log para más información.",
        "一部のネットワーク共有を読み込めませんでした。詳しくはsession.logを確認してください。",
        "Não foi possível ler algumas pastas de rede. Veja os detalhes em session.log.",
        "Impossibile leggere alcune cartelle di rete. Consulta session.log per i dettagli."),
    "GameCube games cannot be played from a network share yet.": (
        "Todavía no se puede jugar a juegos de GameCube desde una carpeta de red.",
        "ネットワーク共有のゲームキューブのゲームはまだ遊べません。",
        "Ainda não é possível jogar jogos de GameCube de uma pasta de rede.",
        "Non è ancora possibile avviare giochi GameCube da una cartella di rete."),
    "The game could not start": ("No se pudo iniciar el juego", "ゲームを起動できませんでした",
                                 "Não foi possível iniciar o jogo", "Impossibile avviare il gioco"),
    "Network games need d2x cIOS, which is not installed. Install d2x cIOS by following the setup guide at wii.hacks.guide, then try again.": (
        "Los juegos de una carpeta de red necesitan d2x cIOS, que no está instalado. Instala d2x cIOS siguiendo la guía de wii.hacks.guide y vuelve a intentarlo.",
        "ネットワーク共有のゲームにはd2x cIOSが必要ですが、インストールされていません。wii.hacks.guideの設定ガイドに従ってd2x cIOSをインストールしてから、もう一度お試しください。",
        "Jogos de uma pasta de rede precisam do d2x cIOS, que não está instalado. Instale o d2x cIOS seguindo o guia em wii.hacks.guide e tente de novo.",
        "I giochi da una cartella di rete richiedono d2x cIOS, che non è installato. Installa d2x cIOS seguendo la guida su wii.hacks.guide, poi riprova."),
    "The game could not be read from the network share. Check that the computer sharing it is on, then try again. See session.log for details.": (
        "No se pudo leer el juego desde la carpeta de red. Comprueba que el ordenador que la comparte está encendido y vuelve a intentarlo. Consulta session.log para más información.",
        "ネットワーク共有からゲームを読み込めませんでした。共有しているパソコンの電源が入っているか確認してから、もう一度お試しください。詳しくはsession.logを確認してください。",
        "Não foi possível ler o jogo da pasta de rede. Verifique se o computador que a compartilha está ligado e tente de novo. Veja os detalhes em session.log.",
        "Impossibile leggere il gioco dalla cartella di rete. Controlla che il computer che la condivide sia acceso, poi riprova. Consulta session.log per i dettagli."),
    "The game's file on the network share has changed since Home listed it. Restart RiftWii so Home finds it again.": (
        "El archivo del juego en la carpeta de red ha cambiado desde que Inicio lo listó. Reinicia RiftWii para que Inicio lo vuelva a encontrar.",
        "ネットワーク共有のゲームのファイルが、ホームに表示された後に変わりました。RiftWiiを再起動して、ホームにもう一度探させてください。",
        "O arquivo do jogo na pasta de rede mudou desde que o Início o listou. Reinicie o RiftWii para que o Início o encontre de novo.",
        "Il file del gioco nella cartella di rete è cambiato da quando la Home lo ha elencato. Riavvia RiftWii perché la Home lo ritrovi."),
})
KO.update({
    "NET": "네트워크",
    "Network share": "네트워크 공유",
    "Some network shares could not be read. See session.log for details.":
        "일부 네트워크 공유를 읽을 수 없습니다. 자세한 내용은 session.log를 확인하세요.",
    "GameCube games cannot be played from a network share yet.":
        "네트워크 공유의 GameCube 게임은 아직 실행할 수 없습니다.",
    "The game could not start": "게임을 시작할 수 없습니다",
    "Network games need d2x cIOS, which is not installed. Install d2x cIOS by following the setup guide at wii.hacks.guide, then try again.":
        "네트워크 공유 게임에는 d2x cIOS가 필요하지만 설치되어 있지 않습니다. wii.hacks.guide의 설치 안내에 따라 d2x cIOS를 설치한 뒤 다시 시도하세요.",
    "The game could not be read from the network share. Check that the computer sharing it is on, then try again. See session.log for details.":
        "네트워크 공유에서 게임을 읽을 수 없습니다. 공유하는 컴퓨터가 켜져 있는지 확인한 뒤 다시 시도하세요. 자세한 내용은 session.log를 확인하세요.",
    "The game's file on the network share has changed since Home listed it. Restart RiftWii so Home finds it again.":
        "홈에 표시된 뒤 네트워크 공유의 게임 파일이 바뀌었습니다. 홈이 다시 찾을 수 있도록 RiftWii를 다시 시작하세요.",
})
FR.update({
    "NET": "RÉSEAU",
    "Network share": "Dossier réseau",
    "Some network shares could not be read. See session.log for details.":
        "Certains dossiers réseau n'ont pas pu être lus. Consultez session.log pour les détails.",
    "GameCube games cannot be played from a network share yet.":
        "Les jeux GameCube ne peuvent pas encore être lancés depuis un dossier réseau.",
    "The game could not start": "Le jeu n'a pas pu démarrer",
    "Network games need d2x cIOS, which is not installed. Install d2x cIOS by following the setup guide at wii.hacks.guide, then try again.":
        "Les jeux d'un dossier réseau ont besoin de d2x cIOS, qui n'est pas installé. Installez d2x cIOS en suivant le guide sur wii.hacks.guide, puis réessayez.",
    "The game could not be read from the network share. Check that the computer sharing it is on, then try again. See session.log for details.":
        "Le jeu n'a pas pu être lu depuis le dossier réseau. Vérifiez que l'ordinateur qui le partage est allumé, puis réessayez. Consultez session.log pour les détails.",
    "The game's file on the network share has changed since Home listed it. Restart RiftWii so Home finds it again.":
        "Le fichier du jeu dans le dossier réseau a changé depuis que l'Accueil l'a listé. Redémarrez RiftWii pour que l'Accueil le retrouve.",
})


# Network share setup, including fixed validation messages from netshare.cpp.
T.update({
    'Network shares': (
        'Carpetas de red',
        'ネットワーク共有',
        'Pastas de rede',
        'Cartelle di rete'),
    'Add share': (
        'Añadir carpeta de red',
        '共有を追加',
        'Adicionar pasta de rede',
        'Aggiungi condivisione'),
    'Edit share': (
        'Editar carpeta de red',
        '共有を編集',
        'Editar pasta de rede',
        'Modifica condivisione'),
    'Edit': (
        'Editar',
        '編集',
        'Editar',
        'Modifica'),
    'Kind': (
        'Tipo',
        '種類',
        'Tipo',
        'Tipo'),
    'Server': (
        'Servidor',
        'サーバー',
        'Servidor',
        'Server'),
    'Share and folder': (
        'Carpeta compartida y ruta',
        '共有とフォルダー',
        'Compartilhamento e pasta',
        'Condivisione e cartella'),
    'User name': (
        'Nombre de usuario',
        'ユーザー名',
        'Nome de usuário',
        'Nome utente'),
    'Password': (
        'Contraseña',
        'パスワード',
        'Senha',
        'Password'),
    'Guest': (
        'Invitado',
        'ゲスト',
        'Convidado',
        'Ospite'),
    'Save': (
        'Guardar',
        '保存',
        'Salvar',
        'Salva'),
    'Symbols': (
        'Símbolos',
        '記号',
        'Símbolos',
        'Simboli'),
    'Test connection': (
        'Probar conexión',
        '接続テスト',
        'Testar conexão',
        'Prova connessione'),
    'Remove share?': (
        '¿Eliminar carpeta de red?',
        '共有を削除しますか？',
        'Remover pasta de rede?',
        'Rimuovere la condivisione?'),
    'Connected. Found {1} games.': (
        'Conectado. Se encontraron {1} juegos.',
        '接続しました。ゲームが{1}本見つかりました。',
        'Conectado. Foram encontrados {1} jogos.',
        'Connesso. Trovati {1} giochi.'),
    'Connected. Found 1 game.': (
        'Conectado. Se encontró 1 juego.',
        '接続しました。ゲームが1本見つかりました。',
        'Conectado. Foi encontrado 1 jogo.',
        'Connesso. Trovato 1 gioco.'),
    'Checking the share and looking for games...': (
        'Comprobando la carpeta y buscando juegos...',
        '共有を確認してゲームを探しています…',
        'Verificando a pasta e procurando jogos...',
        'Verifica della condivisione e ricerca dei giochi...'),
    'The connection test was stopped.': (
        'Se detuvo la prueba de conexión.',
        '接続テストを中止しました。',
        'O teste de conexão foi interrompido.',
        'La prova di connessione è stata interrotta.'),
    'The network is busy. Try Test connection again in a moment.': (
        'La red está ocupada. Vuelve a probar la conexión en un momento.',
        'ネットワークを使用中です。しばらくしてから接続テストをお試しください。',
        'A rede está ocupada. Tente testar a conexão daqui a pouco.',
        'La rete è occupata. Riprova il test di connessione tra poco.'),
    'The server refused the user name or password, or the share name is wrong. Check them, or turn on guest access on the server.': (
        'El servidor rechazó el usuario o la contraseña, o el nombre de la carpeta compartida es incorrecto. Compruébalos o activa el acceso de invitados en el servidor.',
        'ユーザー名やパスワードが拒否されたか、共有名が違います。入力を確認するか、サーバーでゲストアクセスを有効にしてください。',
        'O servidor recusou o usuário ou a senha, ou o nome do compartilhamento está errado. Confira os dados ou ative o acesso de convidados no servidor.',
        'Il server ha rifiutato nome utente o password, oppure il nome della condivisione è errato. Controllali o attiva l’accesso ospite sul server.'),
    'The share name was not found. Check Share and folder on the server.': (
        'No se encontró la carpeta compartida. Comprueba su nombre y ruta en el servidor.',
        '共有名が見つかりません。サーバーの共有とフォルダーを確認してください。',
        'O compartilhamento não foi encontrado. Confira seu nome e a pasta no servidor.',
        'Condivisione non trovata. Controlla condivisione e cartella sul server.'),
    'The folder could not be read. Check its path and read access. See session.log for details.': (
        'No se pudo leer la carpeta. Comprueba su ruta y los permisos de lectura. Consulta session.log para más información.',
        'フォルダーを読めませんでした。パスと読み取り権限を確認してください。詳しくはsession.logを確認してください。',
        'Não foi possível ler a pasta. Confira o caminho e a permissão de leitura. Veja os detalhes em session.log.',
        'Impossibile leggere la cartella. Controlla percorso e permessi di lettura. Vedi session.log per i dettagli.'),
    "Could not connect to the server. Check its address, that it is on, and the Wii's network connection. See session.log for details.": (
        'No se pudo conectar al servidor. Comprueba su dirección, que esté encendido y la conexión de red de Wii. Consulta session.log para más información.',
        'サーバーに接続できませんでした。アドレス、サーバーの電源、Wiiのネットワーク接続を確認してください。詳しくはsession.logを確認してください。',
        'Não foi possível conectar ao servidor. Confira o endereço, se ele está ligado e a conexão de rede do Wii. Veja os detalhes em session.log.',
        'Impossibile collegarsi al server. Controlla l’indirizzo, che sia acceso e la connessione di rete della Wii. Vedi session.log per i dettagli.'),
    'SMB: Windows, Samba or a NAS. NFS: an NFSv4.0 export.': (
        'SMB: Windows, Samba o un NAS. NFS: una carpeta exportada con NFSv4.0.',
        'SMBはWindows、Samba、NAS用です。NFSはNFSv4.0の公開フォルダー用です。',
        'SMB: Windows, Samba ou NAS. NFS: uma pasta exportada por NFSv4.0.',
        'SMB: Windows, Samba o NAS. NFS: una cartella esportata con NFSv4.0.'),
    'Enter an IP address or server name, without a protocol, port or folder.': (
        'Introduce una dirección IP o nombre de servidor, sin protocolo, puerto ni carpeta.',
        'IPアドレスかサーバー名を入力してください。プロトコル、ポート、フォルダーは含めません。',
        'Digite um endereço IP ou nome de servidor, sem protocolo, porta ou pasta.',
        'Inserisci un indirizzo IP o nome del server, senza protocollo, porta o cartella.'),
    "For example, Games/wbfs. NFS uses the path from the server's NFSv4 root.": (
        'Por ejemplo, Games/wbfs. NFS usa la ruta desde la raíz NFSv4 del servidor.',
        '例：Games/wbfs。NFSではサーバーのNFSv4ルートからのパスを使います。',
        'Por exemplo, Games/wbfs. NFS usa o caminho a partir da raiz NFSv4 do servidor.',
        'Per esempio, Games/wbfs. NFS usa il percorso dalla radice NFSv4 del server.'),
    'SMB only. Leave empty for guest access. At most 31 ASCII characters.': (
        'Solo SMB. Déjalo vacío para acceder como invitado. Hasta 31 caracteres ASCII.',
        'SMB専用です。ゲストで接続するには空欄にします。ASCII文字で31文字までです。',
        'Apenas SMB. Deixe vazio para acesso de convidado. Até 31 caracteres ASCII.',
        'Solo SMB. Lascia vuoto per l’accesso ospite. Massimo 31 caratteri ASCII.'),
    'SMB only. At most 31 ASCII characters. The password stays masked and is saved as plain text on the SD card.': (
        'Solo SMB. Hasta 31 caracteres ASCII. La contraseña se oculta en pantalla y se guarda como texto en la tarjeta SD.',
        'SMB専用です。ASCII文字で31文字までです。パスワードは画面では隠され、SDカードには平文で保存されます。',
        'Apenas SMB. Até 31 caracteres ASCII. A senha fica oculta na tela e é salva como texto simples no cartão SD.',
        'Solo SMB. Massimo 31 caratteri ASCII. La password resta nascosta sullo schermo ed è salvata in chiaro sulla scheda SD.'),
    'Check these details without saving. The menu keeps responding while the share is checked.': (
        'Comprueba estos datos sin guardarlos. El menú sigue respondiendo durante la prueba.',
        '保存せずに入力内容を確認します。共有の確認中もメニューを操作できます。',
        'Confira estes dados sem salvar. O menu continua respondendo durante a verificação.',
        'Verifica questi dati senza salvarli. Il menu continua a rispondere durante la verifica.'),
    'Save to shares.txt and look for games again on Home. B goes back without saving.': (
        'Guarda en shares.txt y vuelve a buscar juegos en Inicio. B vuelve sin guardar.',
        'shares.txtに保存し、ホームでゲームを探し直します。Bで保存せずに戻ります。',
        'Salva em shares.txt e procura jogos de novo no Início. B volta sem salvar.',
        'Salva in shares.txt e cerca di nuovo i giochi nella Home. B torna indietro senza salvare.'),
    'Add an SMB or NFS share. You can keep up to 32 shares.': (
        'Añade una carpeta de red SMB o NFS. Puedes guardar hasta 32.',
        'SMBかNFSの共有を追加します。32個まで保存できます。',
        'Adicione uma pasta de rede SMB ou NFS. Você pode guardar até 32.',
        'Aggiungi una condivisione SMB o NFS. Puoi salvarne fino a 32.'),
    'Some lines in shares.txt could not be used.': (
        'No se pudieron usar algunas líneas de shares.txt.',
        'shares.txtの一部の行を使えませんでした。',
        'Algumas linhas de shares.txt não puderam ser usadas.',
        'Alcune righe di shares.txt non sono utilizzabili.'),
    'Those lines are kept unchanged. See session.log for details.': (
        'Esas líneas se conservan sin cambios. Consulta session.log para más información.',
        'その行は変更せずに残します。詳しくはsession.logを確認してください。',
        'Essas linhas são mantidas sem mudanças. Veja os detalhes em session.log.',
        'Queste righe restano invariate. Vedi session.log per i dettagli.'),
    'Add, edit, remove or test the network shares that hold your games.': (
        'Añade, edita, elimina o prueba las carpetas de red que guardan tus juegos.',
        'ゲームを置いたネットワーク共有を追加、編集、削除、テストします。',
        'Adicione, edite, remova ou teste as pastas de rede dos seus jogos.',
        'Aggiungi, modifica, rimuovi o prova le condivisioni di rete con i tuoi giochi.'),
    'Could not read shares.txt. Check the SD card and the 64 KiB file limit.': (
        'No se pudo leer shares.txt. Comprueba la tarjeta SD y el límite de 64 KiB.',
        'shares.txtを読めませんでした。SDカードとファイルが64 KiB以内かを確認してください。',
        'Não foi possível ler shares.txt. Confira o cartão SD e o limite de 64 KiB do arquivo.',
        'Impossibile leggere shares.txt. Controlla la scheda SD e il limite di 64 KiB del file.'),
    'The share changed. Open Network shares again.': (
        'La carpeta de red cambió. Abre Carpetas de red de nuevo.',
        '共有が変わりました。ネットワーク共有を開き直してください。',
        'A pasta de rede mudou. Abra Pastas de rede de novo.',
        'La condivisione è cambiata. Riapri Cartelle di rete.'),
    'At most 32 shares may be configured. Remove a share first.': (
        'Se pueden configurar hasta 32 carpetas de red. Elimina una primero.',
        '共有は32個までです。先に1個削除してください。',
        'Você pode configurar até 32 pastas de rede. Remova uma primeiro.',
        'Puoi configurare fino a 32 condivisioni. Prima rimuovine una.'),
    'Enter a valid server IP address or name (up to 253 bytes).': (
        'Introduce una dirección IP o nombre de servidor válido (hasta 253 bytes).',
        '有効なサーバーのIPアドレスか名前を入力してください（253バイトまで）。',
        'Digite um endereço IP ou nome de servidor válido (até 253 bytes).',
        'Inserisci un indirizzo IP o nome server valido (massimo 253 byte).'),
    'User name and password must each use at most 31 ASCII characters, with no control characters.': (
        'El usuario y la contraseña admiten hasta 31 caracteres ASCII cada uno, sin caracteres de control.',
        'ユーザー名とパスワードはそれぞれASCII文字で31文字までです。制御文字は使えません。',
        'Usuário e senha devem ter até 31 caracteres ASCII cada, sem caracteres de controle.',
        'Nome utente e password devono avere al massimo 31 caratteri ASCII ciascuno, senza caratteri di controllo.'),
    'Leave the password empty for guest access. NFS does not use a user name or password.': (
        'Deja la contraseña vacía para acceder como invitado. NFS no usa usuario ni contraseña.',
        'ゲストで接続するにはパスワードを空欄にします。NFSではユーザー名もパスワードも使いません。',
        'Deixe a senha vazia para acesso de convidado. NFS não usa usuário nem senha.',
        'Lascia vuota la password per l’accesso ospite. NFS non usa nome utente o password.'),
    'The share name must fit in 255 bytes and the folder must fit in 768 bytes.': (
        'El nombre compartido admite hasta 255 bytes y la carpeta hasta 768 bytes.',
        '共有名は255バイト以内、フォルダーは768バイト以内にしてください。',
        'O nome do compartilhamento deve ter até 255 bytes e a pasta até 768 bytes.',
        'Il nome della condivisione deve stare in 255 byte e la cartella in 768 byte.'),
    'Use a share and folder path of at most 768 bytes, with at most 32 names of 255 bytes. No empty names, dot names, colons, backslashes or control characters.': (
        'Usa una ruta de hasta 768 bytes, con hasta 32 nombres de 255 bytes. Sin nombres vacíos, . o .., dos puntos, barras inversas ni caracteres de control.',
        '共有とフォルダーのパスは768バイト以内、名前は各255バイトで32個までです。空の名前、.や..、コロン、バックスラッシュ、制御文字は使えません。',
        'Use um caminho de até 768 bytes, até 32 nomes de 255 bytes. Sem nomes vazios, . ou .., dois-pontos, barras invertidas ou caracteres de controle.',
        'Usa un percorso di al massimo 768 byte, con al massimo 32 nomi di 255 byte. Niente nomi vuoti, . o .., due punti, barre inverse o caratteri di controllo.'),
    'The encoded share address must fit in 2048 bytes and use valid text.': (
        'La dirección codificada debe caber en 2048 bytes y usar texto válido.',
        '変換後の共有アドレスは2048バイト以内の有効な文字列にしてください。',
        'O endereço codificado deve caber em 2048 bytes e usar texto válido.',
        'L’indirizzo codificato deve stare in 2048 byte e usare testo valido.'),
    'shares.txt exceeds 64 KiB. Make room in the file on a computer.': (
        'shares.txt supera 64 KiB. Reduce el archivo en un ordenador.',
        'shares.txtが64 KiBを超えています。パソコンでファイルを小さくしてください。',
        'shares.txt passa de 64 KiB. Reduza o arquivo em um computador.',
        'shares.txt supera 64 KiB. Riduci il file su un computer.'),
    'Could not save shares.txt. Check that the SD card has room and can be written.': (
        'No se pudo guardar shares.txt. Comprueba que la tarjeta SD tenga espacio y permita escribir.',
        'shares.txtを保存できませんでした。SDカードの空き容量と書き込みができるかを確認してください。',
        'Não foi possível salvar shares.txt. Confira se o cartão SD tem espaço e permite gravação.',
        'Impossibile salvare shares.txt. Controlla che la scheda SD abbia spazio e sia scrivibile.'),
})
KO.update({
    'Network shares':
        '네트워크 공유',
    'Add share':
        '공유 추가',
    'Edit share':
        '공유 편집',
    'Edit':
        '편집',
    'Kind':
        '종류',
    'Server':
        '서버',
    'Share and folder':
        '공유 및 폴더',
    'User name':
        '사용자 이름',
    'Password':
        '비밀번호',
    'Guest':
        '게스트',
    'Save':
        '저장',
    'Symbols':
        '기호',
    'Test connection':
        '연결 테스트',
    'Remove share?':
        '공유를 삭제할까요?',
    'Connected. Found {1} games.':
        '연결했습니다. 게임 {1}개를 찾았습니다.',
    'Connected. Found 1 game.':
        '연결했습니다. 게임 1개를 찾았습니다.',
    'Checking the share and looking for games...':
        '공유를 확인하고 게임을 찾는 중...',
    'The connection test was stopped.':
        '연결 테스트를 중지했습니다.',
    'The network is busy. Try Test connection again in a moment.':
        '네트워크가 사용 중입니다. 잠시 후 연결 테스트를 다시 시도하세요.',
    'The server refused the user name or password, or the share name is wrong. Check them, or turn on guest access on the server.':
        '서버가 사용자 이름이나 비밀번호를 거부했거나 공유 이름이 잘못되었습니다. 입력을 확인하거나 서버에서 게스트 접근을 켜세요.',
    'The share name was not found. Check Share and folder on the server.':
        '공유 이름을 찾지 못했습니다. 서버의 공유 및 폴더를 확인하세요.',
    'The folder could not be read. Check its path and read access. See session.log for details.':
        '폴더를 읽지 못했습니다. 경로와 읽기 권한을 확인하세요. 자세한 내용은 session.log를 확인하세요.',
    "Could not connect to the server. Check its address, that it is on, and the Wii's network connection. See session.log for details.":
        '서버에 연결하지 못했습니다. 주소, 서버 전원과 Wii의 네트워크 연결을 확인하세요. 자세한 내용은 session.log를 확인하세요.',
    'SMB: Windows, Samba or a NAS. NFS: an NFSv4.0 export.':
        'SMB: Windows, Samba 또는 NAS. NFS: NFSv4.0으로 내보낸 폴더.',
    'Enter an IP address or server name, without a protocol, port or folder.':
        '프로토콜, 포트, 폴더를 빼고 IP 주소나 서버 이름을 입력하세요.',
    "For example, Games/wbfs. NFS uses the path from the server's NFSv4 root.":
        '예: Games/wbfs. NFS는 서버의 NFSv4 루트부터의 경로를 사용합니다.',
    'SMB only. Leave empty for guest access. At most 31 ASCII characters.':
        'SMB 전용. 게스트 접근은 비워 두세요. ASCII 문자 최대 31자.',
    'SMB only. At most 31 ASCII characters. The password stays masked and is saved as plain text on the SD card.':
        'SMB 전용. ASCII 문자 최대 31자. 비밀번호는 화면에서 가려지며 SD 카드에는 일반 텍스트로 저장됩니다.',
    'Check these details without saving. The menu keeps responding while the share is checked.':
        '저장하지 않고 입력을 확인합니다. 공유를 확인하는 동안에도 메뉴가 응답합니다.',
    'Save to shares.txt and look for games again on Home. B goes back without saving.':
        'shares.txt에 저장하고 홈에서 게임을 다시 찾습니다. B는 저장하지 않고 돌아갑니다.',
    'Add an SMB or NFS share. You can keep up to 32 shares.':
        'SMB 또는 NFS 공유를 추가합니다. 최대 32개까지 저장할 수 있습니다.',
    'Some lines in shares.txt could not be used.':
        'shares.txt의 일부 줄을 사용할 수 없습니다.',
    'Those lines are kept unchanged. See session.log for details.':
        '해당 줄은 그대로 유지됩니다. 자세한 내용은 session.log를 확인하세요.',
    'Add, edit, remove or test the network shares that hold your games.':
        '게임이 있는 네트워크 공유를 추가, 편집, 삭제하거나 테스트합니다.',
    'Could not read shares.txt. Check the SD card and the 64 KiB file limit.':
        'shares.txt를 읽지 못했습니다. SD 카드와 파일 크기 제한 64 KiB를 확인하세요.',
    'The share changed. Open Network shares again.':
        '공유가 변경되었습니다. 네트워크 공유를 다시 여세요.',
    'At most 32 shares may be configured. Remove a share first.':
        '공유는 최대 32개까지 설정할 수 있습니다. 먼저 하나를 삭제하세요.',
    'Enter a valid server IP address or name (up to 253 bytes).':
        '올바른 서버 IP 주소나 이름을 입력하세요(최대 253바이트).',
    'User name and password must each use at most 31 ASCII characters, with no control characters.':
        '사용자 이름과 비밀번호는 각각 제어 문자 없는 ASCII 문자 최대 31자여야 합니다.',
    'Leave the password empty for guest access. NFS does not use a user name or password.':
        '게스트 접근은 비밀번호를 비워 두세요. NFS는 사용자 이름이나 비밀번호를 사용하지 않습니다.',
    'The share name must fit in 255 bytes and the folder must fit in 768 bytes.':
        '공유 이름은 255바이트 이내, 폴더는 768바이트 이내이어야 합니다.',
    'Use a share and folder path of at most 768 bytes, with at most 32 names of 255 bytes. No empty names, dot names, colons, backslashes or control characters.':
        '공유 및 폴더 경로는 768바이트 이내, 이름은 각 255바이트로 최대 32개입니다. 빈 이름, . 또는 .., 콜론, 역슬래시, 제어 문자는 사용할 수 없습니다.',
    'The encoded share address must fit in 2048 bytes and use valid text.':
        '인코딩된 공유 주소는 2048바이트 이내의 올바른 텍스트여야 합니다.',
    'shares.txt exceeds 64 KiB. Make room in the file on a computer.':
        'shares.txt가 64 KiB를 초과합니다. 컴퓨터에서 파일 크기를 줄이세요.',
    'Could not save shares.txt. Check that the SD card has room and can be written.':
        'shares.txt를 저장하지 못했습니다. SD 카드의 여유 공간과 쓰기 가능 여부를 확인하세요.',
})
FR.update({
    'Network shares':
        'Dossiers réseau',
    'Add share':
        'Ajouter un partage',
    'Edit share':
        'Modifier le partage',
    'Edit':
        'Modifier',
    'Kind':
        'Type',
    'Server':
        'Serveur',
    'Share and folder':
        'Partage et dossier',
    'User name':
        'Nom d’utilisateur',
    'Password':
        'Mot de passe',
    'Guest':
        'Invité',
    'Save':
        'Enregistrer',
    'Symbols':
        'Symboles',
    'Test connection':
        'Tester la connexion',
    'Remove share?':
        'Supprimer le partage ?',
    'Connected. Found {1} games.':
        'Connecté. {1} jeux trouvés.',
    'Connected. Found 1 game.':
        'Connecté. 1 jeu trouvé.',
    'Checking the share and looking for games...':
        'Vérification du partage et recherche des jeux...',
    'The connection test was stopped.':
        'Le test de connexion a été arrêté.',
    'The network is busy. Try Test connection again in a moment.':
        'Le réseau est occupé. Réessayez le test de connexion dans un instant.',
    'The server refused the user name or password, or the share name is wrong. Check them, or turn on guest access on the server.':
        'Le serveur a refusé le nom d’utilisateur ou le mot de passe, ou le nom du partage est incorrect. Vérifiez-les ou activez l’accès invité sur le serveur.',
    'The share name was not found. Check Share and folder on the server.':
        'Le partage est introuvable. Vérifiez le partage et le dossier sur le serveur.',
    'The folder could not be read. Check its path and read access. See session.log for details.':
        'Impossible de lire le dossier. Vérifiez son chemin et les droits de lecture. Consultez session.log pour les détails.',
    "Could not connect to the server. Check its address, that it is on, and the Wii's network connection. See session.log for details.":
        'Impossible de se connecter au serveur. Vérifiez son adresse, qu’il est allumé et la connexion réseau de la Wii. Consultez session.log pour les détails.',
    'SMB: Windows, Samba or a NAS. NFS: an NFSv4.0 export.':
        'SMB : Windows, Samba ou NAS. NFS : un dossier exporté en NFSv4.0.',
    'Enter an IP address or server name, without a protocol, port or folder.':
        'Saisissez une adresse IP ou un nom de serveur, sans protocole, port ni dossier.',
    "For example, Games/wbfs. NFS uses the path from the server's NFSv4 root.":
        'Par exemple, Games/wbfs. NFS utilise le chemin depuis la racine NFSv4 du serveur.',
    'SMB only. Leave empty for guest access. At most 31 ASCII characters.':
        'SMB uniquement. Laissez vide pour l’accès invité. 31 caractères ASCII au maximum.',
    'SMB only. At most 31 ASCII characters. The password stays masked and is saved as plain text on the SD card.':
        'SMB uniquement. 31 caractères ASCII au maximum. Le mot de passe reste masqué à l’écran et est enregistré en clair sur la carte SD.',
    'Check these details without saving. The menu keeps responding while the share is checked.':
        'Vérifie ces informations sans enregistrer. Le menu reste réactif pendant le test.',
    'Save to shares.txt and look for games again on Home. B goes back without saving.':
        'Enregistre dans shares.txt et relance la recherche des jeux dans l’accueil. B revient sans enregistrer.',
    'Add an SMB or NFS share. You can keep up to 32 shares.':
        'Ajoutez un partage SMB ou NFS. Vous pouvez en conserver jusqu’à 32.',
    'Some lines in shares.txt could not be used.':
        'Certaines lignes de shares.txt sont inutilisables.',
    'Those lines are kept unchanged. See session.log for details.':
        'Ces lignes restent inchangées. Consultez session.log pour les détails.',
    'Add, edit, remove or test the network shares that hold your games.':
        'Ajoutez, modifiez, supprimez ou testez les partages réseau qui contiennent vos jeux.',
    'Could not read shares.txt. Check the SD card and the 64 KiB file limit.':
        'Impossible de lire shares.txt. Vérifiez la carte SD et la limite de 64 KiB du fichier.',
    'The share changed. Open Network shares again.':
        'Le partage a changé. Rouvrez Dossiers réseau.',
    'At most 32 shares may be configured. Remove a share first.':
        'Vous pouvez configurer jusqu’à 32 partages. Supprimez-en un d’abord.',
    'Enter a valid server IP address or name (up to 253 bytes).':
        'Saisissez une adresse IP ou un nom de serveur valide (253 octets au maximum).',
    'User name and password must each use at most 31 ASCII characters, with no control characters.':
        'Le nom d’utilisateur et le mot de passe acceptent chacun 31 caractères ASCII au maximum, sans caractères de contrôle.',
    'Leave the password empty for guest access. NFS does not use a user name or password.':
        'Laissez le mot de passe vide pour l’accès invité. NFS n’utilise ni nom d’utilisateur ni mot de passe.',
    'The share name must fit in 255 bytes and the folder must fit in 768 bytes.':
        'Le nom du partage doit tenir dans 255 octets et le dossier dans 768 octets.',
    'Use a share and folder path of at most 768 bytes, with at most 32 names of 255 bytes. No empty names, dot names, colons, backslashes or control characters.':
        'Utilisez un chemin de 768 octets au maximum, avec au plus 32 noms de 255 octets. Aucun nom vide, . ou .., deux-points, barre oblique inverse ni caractère de contrôle.',
    'The encoded share address must fit in 2048 bytes and use valid text.':
        'L’adresse encodée du partage doit tenir dans 2048 octets et utiliser du texte valide.',
    'shares.txt exceeds 64 KiB. Make room in the file on a computer.':
        'shares.txt dépasse 64 KiB. Réduisez le fichier sur un ordinateur.',
    'Could not save shares.txt. Check that the SD card has room and can be written.':
        'Impossible d’enregistrer shares.txt. Vérifiez que la carte SD a de la place et permet l’écriture.',
})

T['The server refused SMB or requires unsupported settings. It must allow SMB 3.0 without required signing or encryption.'] = (
    'El servidor rechazó SMB o requiere opciones no compatibles. Debe permitir SMB 3.0 sin exigir firma ni cifrado.',
    'サーバーがSMBを拒否したか、非対応の設定を要求しています。署名や暗号化を必須にせず、SMB 3.0を許可する必要があります。',
    'O servidor recusou SMB ou exige opções não suportadas. Ele deve permitir SMB 3.0 sem exigir assinatura ou criptografia.',
    'Il server ha rifiutato SMB o richiede impostazioni non supportate. Deve consentire SMB 3.0 senza firma o cifratura obbligatorie.',
)
KO['The server refused SMB or requires unsupported settings. It must allow SMB 3.0 without required signing or encryption.'] = '서버가 SMB를 거부했거나 지원하지 않는 설정이 필요합니다. 서명이나 암호화를 필수로 요구하지 않는 SMB 3.0을 허용해야 합니다.'
FR['The server refused SMB or requires unsupported settings. It must allow SMB 3.0 without required signing or encryption.'] = 'Le serveur a refusé SMB ou exige des réglages non pris en charge. Il doit autoriser SMB 3.0 sans signature ni chiffrement obligatoires.'

T["The server accepted the login, but this user may not read the share. Check the share's permissions."] = (
    'El servidor aceptó el inicio de sesión, pero este usuario no tiene permiso para leer la carpeta compartida. Comprueba sus permisos.',
    'ログインできましたが、このユーザーは共有を読み取れません。共有のアクセス権限を確認してください。',
    'O servidor aceitou o login, mas este usuário não pode ler o compartilhamento. Confira as permissões do compartilhamento.',
    'Il server ha accettato l’accesso, ma questo utente non può leggere la condivisione. Controlla i permessi della condivisione.',
)
KO["The server accepted the login, but this user may not read the share. Check the share's permissions."] = '서버가 로그인을 허용했지만 이 사용자는 공유를 읽을 수 없습니다. 공유 권한을 확인하세요.'
FR["The server accepted the login, but this user may not read the share. Check the share's permissions."] = 'Le serveur a accepté la connexion, mais cet utilisateur ne peut pas lire le partage. Vérifiez les permissions du partage.'

T['The connection could not be set up. See session.log for details.'] = (
    'No se pudo establecer la conexión. Consulta session.log para más información.',
    '接続できませんでした。詳しくはsession.logを確認してください。',
    'Não foi possível estabelecer a conexão. Veja os detalhes em session.log.',
    'Impossibile stabilire la connessione. Vedi session.log per i dettagli.',
)
KO['The connection could not be set up. See session.log for details.'] = '연결하지 못했습니다. 자세한 내용은 session.log를 확인하세요.'
FR['The connection could not be set up. See session.log for details.'] = 'Impossible d’établir la connexion. Consultez session.log pour les détails.'

# Choosing cheat files and editing their code lines.
T.update({
    "Cheat file: {1}": (
        "Archivo de trucos: {1}", "コードファイル: {1}",
        "Arquivo de códigos: {1}", "File dei trucchi: {1}"),
    "Edit code": (
        "Editar código", "コードを編集", "Editar código", "Modifica codice"),
    "Line {1}": (
        "Línea {1}", "{1}行目", "Linha {1}", "Riga {1}"),
    "Choose a line to edit, then Save. Cancel keeps the file as it was.": (
        "Elige una línea para editar y luego Guardar. Cancelar deja el archivo como estaba.",
        "編集する行を選び、保存してください。キャンセルするとファイルは変更されません。",
        "Escolha uma linha para editar e depois Salvar. Cancelar mantém o arquivo como estava.",
        "Scegli una riga da modificare, poi Salva. Annulla lascia il file com’era."),
    "Could not save code. Check that the drive has room and can be written.": (
        "No se pudo guardar el código. Comprueba que la unidad tenga espacio y permita escribir.",
        "コードを保存できませんでした。ドライブの空き容量と書き込みを確認してください。",
        "Não foi possível salvar o código. Verifique se a unidade tem espaço e permite gravação.",
        "Impossibile salvare il codice. Controlla che l’unità abbia spazio e consenta la scrittura."),
    "The code was saved, but the USB drive could not be read again. Restart RiftWii to use it.": (
        "El código se guardó, pero la unidad USB no se pudo volver a leer. Reinicia RiftWii para usarla.",
        "コードは保存されましたが、USBドライブをもう一度読み込めませんでした。使うにはRiftWiiを再起動してください。",
        "O código foi salvo, mas não foi possível ler a unidade USB de novo. Reinicie o RiftWii para usá-la.",
        "Il codice è stato salvato, ma non è stato possibile rileggere l’unità USB. Riavvia RiftWii per usarla."),
    "The cheat file changed while you were editing, so the code was not saved. Open Edit code again.": (
        "El archivo de trucos cambió mientras lo editabas, así que el código no se guardó. Vuelve a abrir Editar código.",
        "編集中にコードファイルが変更されたため、コードは保存されませんでした。もう一度「コードを編集」を開いてください。",
        "O arquivo de códigos mudou enquanto você editava, então o código não foi salvo. Abra Editar código de novo.",
        "Il file dei trucchi è cambiato mentre lo modificavi, quindi il codice non è stato salvato. Apri di nuovo Modifica codice."),
    "Saved the code of {1}.": (
        "Se guardó el código de {1}.", "{1}のコードを保存しました。",
        "O código de {1} foi salvo.", "Codice di {1} salvato."),
    "Downloaded cheats to {1}. Your chosen file stays selected.": (
        "Trucos descargados en {1}. El archivo que elegiste sigue seleccionado.",
        "コードを{1}にダウンロードしました。選んだファイルはそのままです。",
        "Códigos baixados em {1}. O arquivo escolhido continua selecionado.",
        "Trucchi scaricati in {1}. Il file scelto resta selezionato."),
})
KO.update({
    "Cheat file: {1}": "치트 파일: {1}",
    "Saved the code of {1}.": "{1}의 코드를 저장했습니다.",
    "The code was saved, but the USB drive could not be read again. Restart RiftWii to use it.":
        "코드는 저장되었지만 USB 드라이브를 다시 읽지 못했습니다. 사용하려면 RiftWii를 다시 시작하세요.",
    "The cheat file changed while you were editing, so the code was not saved. Open Edit code again.":
        "편집하는 동안 치트 파일이 바뀌어서 코드가 저장되지 않았습니다. 코드 편집을 다시 여세요.",
    "Edit code": "코드 편집",
    "Line {1}": "{1}번째 줄",
    "Choose a line to edit, then Save. Cancel keeps the file as it was.":
        "편집할 줄을 선택한 후 저장하세요. 취소하면 파일이 그대로 유지됩니다.",
    "Could not save code. Check that the drive has room and can be written.":
        "코드를 저장하지 못했습니다. 드라이브에 여유 공간이 있고 쓰기가 가능한지 확인하세요.",
    "Downloaded cheats to {1}. Your chosen file stays selected.":
        "치트를 {1}에 다운로드했습니다. 선택한 파일은 그대로 유지됩니다.",
})
FR.update({
    "Cheat file: {1}": "Fichier de codes : {1}",
    "Saved the code of {1}.": "Code de {1} enregistré.",
    "The code was saved, but the USB drive could not be read again. Restart RiftWii to use it.":
        "Le code a été enregistré, mais le stockage USB n'a pas pu être relu. Redémarrez RiftWii pour l'utiliser.",
    "The cheat file changed while you were editing, so the code was not saved. Open Edit code again.":
        "Le fichier de codes a changé pendant la modification, le code n'a donc pas été enregistré. Rouvrez Modifier le code.",
    "Edit code": "Modifier le code",
    "Line {1}": "Ligne {1}",
    "Choose a line to edit, then Save. Cancel keeps the file as it was.":
        "Choisissez une ligne à modifier, puis Enregistrer. Annuler garde le fichier tel quel.",
    "Could not save code. Check that the drive has room and can be written.":
        "Impossible d’enregistrer le code. Vérifiez que le support a de la place et permet l’écriture.",
    "Downloaded cheats to {1}. Your chosen file stays selected.":
        "Codes téléchargés dans {1}. Le fichier choisi reste sélectionné.",
})

T.update({
    "Start at power-on": (
        "Iniciar al encender",
        "電源オンで起動",
        "Iniciar ao ligar",
        "Avvia all'accensione"),
    "Starts RiftWii when the Wii is turned on.": (
        "Inicia RiftWii al encender la Wii.",
        "Wiiの電源を入れるとRiftWiiを起動します。",
        "Inicia o RiftWii quando o Wii é ligado.",
        "Avvia RiftWii quando accendi la Wii."),
    "RiftWii can't read this Priiloader's settings. Update Priiloader, then try again.": (
        "RiftWii no puede leer los ajustes de este Priiloader. Actualiza Priiloader y vuelve a intentarlo.",
        "RiftWiiはこのPriiloaderの設定を読めません。Priiloaderを更新してから、もう一度試してください。",
        "O RiftWii não consegue ler as configurações deste Priiloader. Atualize o Priiloader e tente de novo.",
        "RiftWii non riesce a leggere le impostazioni di questo Priiloader. Aggiorna Priiloader, poi riprova."),
    "Priiloader starts another program now. Turning this on keeps a copy of it on the SD card, and turning it off puts it back.": (
        "Ahora Priiloader inicia otro programa. Al activar esto se guarda una copia en la tarjeta SD, y al desactivarlo se vuelve a poner.",
        "今、Priiloaderは別のプログラムを起動します。オンにするとそのコピーをSDカードに保存し、オフにすると元に戻します。",
        "Agora o Priiloader inicia outro programa. Ao ativar isto, uma cópia fica no cartão SD, e ao desativar ele volta.",
        "Ora Priiloader avvia un altro programma. Attivando questa opzione se ne conserva una copia sulla scheda SD, e disattivandola viene rimesso."),
    "When this is on, Priiloader starts the RiftWii on your SD card or USB drive as the Wii turns on, so updates apply right away.": (
        "Cuando esto está activado, Priiloader inicia el RiftWii de tu tarjeta SD o unidad USB al encender la Wii, así que las actualizaciones se aplican enseguida.",
        "オンのときは、Wiiの電源を入れるとPriiloaderがSDカードかUSBドライブのRiftWiiを起動するので、更新はすぐに反映されます。",
        "Quando isto está ativado, o Priiloader inicia o RiftWii do cartão SD ou da unidade USB ao ligar o Wii, então as atualizações valem na hora.",
        "Quando è attivo, Priiloader avvia il RiftWii sulla scheda SD o sull'unità USB all'accensione della Wii, così gli aggiornamenti valgono subito."),
    "RiftWii couldn't write to the SD card, so nothing was changed.": (
        "RiftWii no pudo escribir en la tarjeta SD, así que no se cambió nada.",
        "RiftWiiがSDカードに書き込めなかったので、何も変更していません。",
        "O RiftWii não conseguiu gravar no cartão SD, então nada foi mudado.",
        "RiftWii non è riuscito a scrivere sulla scheda SD, quindi non è cambiato nulla."),
    "RiftWii couldn't read Priiloader's files, so nothing was changed.": (
        "RiftWii no pudo leer los archivos de Priiloader, así que no se cambió nada.",
        "RiftWiiがPriiloaderのファイルを読めなかったので、何も変更していません。",
        "O RiftWii não conseguiu ler os arquivos do Priiloader, então nada foi mudado.",
        "RiftWii non è riuscito a leggere i file di Priiloader, quindi non è cambiato nulla."),
    "On. Priiloader starts RiftWii the next time you turn on the Wii.": (
        "Activado. Priiloader iniciará RiftWii la próxima vez que enciendas la Wii.",
        "オンにしました。次にWiiの電源を入れると、PriiloaderがRiftWiiを起動します。",
        "Ativado. O Priiloader inicia o RiftWii na próxima vez que você ligar o Wii.",
        "Attivato. Priiloader avvierà RiftWii la prossima volta che accendi la Wii."),
    "Off. Priiloader starts what it started before.": (
        "Desactivado. Priiloader inicia lo mismo que antes.",
        "オフにしました。Priiloaderは前と同じものを起動します。",
        "Desativado. O Priiloader inicia o mesmo que antes.",
        "Disattivato. Priiloader avvia ciò che avviava prima."),
    "This needs the channel installer from RiftWii's download (apps/riftwii_channel) on the SD card.": (
        "Esto necesita el instalador del canal de la descarga de RiftWii (apps/riftwii_channel) en la tarjeta SD.",
        "これには、RiftWiiのダウンロードに入っているチャンネルインストーラー（apps/riftwii_channel）がSDカードに必要です。",
        "Isto precisa do instalador do canal do download do RiftWii (apps/riftwii_channel) no cartão SD.",
        "Serve l'installer del canale incluso nel download di RiftWii (apps/riftwii_channel) sulla scheda SD."),
    "The channel installer on the SD card is damaged. Copy apps/riftwii_channel from RiftWii's download again.": (
        "El instalador del canal de la tarjeta SD está dañado. Vuelve a copiar apps/riftwii_channel de la descarga de RiftWii.",
        "SDカードのチャンネルインストーラーが壊れています。RiftWiiのダウンロードからapps/riftwii_channelをもう一度コピーしてください。",
        "O instalador do canal no cartão SD está danificado. Copie de novo apps/riftwii_channel do download do RiftWii.",
        "L'installer del canale sulla scheda SD è danneggiato. Copia di nuovo apps/riftwii_channel dal download di RiftWii."),
    "Priiloader hasn't saved its settings yet. Turn the Wii off and on once, then try again.": (
        "Priiloader aún no ha guardado sus ajustes. Apaga y enciende la Wii una vez y vuelve a intentarlo.",
        "Priiloaderはまだ設定を保存していません。Wiiの電源を一度切って入れ直してから、もう一度試してください。",
        "O Priiloader ainda não salvou as configurações. Desligue e ligue o Wii uma vez e tente de novo.",
        "Priiloader non ha ancora salvato le impostazioni. Spegni e riaccendi la Wii una volta, poi riprova."),
    "The Wii didn't let RiftWii change Priiloader. Start RiftWii from the Homebrew Channel, then try again.": (
        "La Wii no dejó que RiftWii cambiara Priiloader. Abre RiftWii desde el Canal Homebrew y vuelve a intentarlo.",
        "WiiがRiftWiiにPriiloaderの変更を許可しませんでした。Homebrew ChannelからRiftWiiを起動して、もう一度試してください。",
        "O Wii não deixou o RiftWii mudar o Priiloader. Abra o RiftWii pelo Homebrew Channel e tente de novo.",
        "La Wii non ha permesso a RiftWii di modificare Priiloader. Avvia RiftWii dall'Homebrew Channel, poi riprova."),
    "The program Priiloader starts now couldn't be saved to the SD card, so nothing was changed.": (
        "No se pudo guardar en la tarjeta SD el programa que inicia Priiloader ahora, así que no se cambió nada.",
        "今Priiloaderが起動するプログラムをSDカードに保存できなかったので、何も変更していません。",
        "Não deu para salvar no cartão SD o programa que o Priiloader inicia agora, então nada foi mudado.",
        "Non è stato possibile salvare sulla scheda SD il programma che Priiloader avvia ora, quindi non è cambiato nulla."),
    "RiftWii ran out of memory. Restart RiftWii, then try again.": (
        "RiftWii se quedó sin memoria. Reinicia RiftWii y vuelve a intentarlo.",
        "RiftWiiのメモリーが足りなくなりました。RiftWiiを再起動してから、もう一度試してください。",
        "O RiftWii ficou sem memória. Reinicie o RiftWii e tente de novo.",
        "RiftWii ha esaurito la memoria. Riavvia RiftWii, poi riprova."),
    "A change to Priiloader didn't finish. Turn this off to put back what Priiloader started before.": (
        "Un cambio en Priiloader no terminó. Desactiva esto para recuperar lo que Priiloader iniciaba antes.",
        "Priiloaderの変更が途中で止まりました。オフにすると、Priiloaderが前に起動していたものに戻します。",
        "Uma mudança no Priiloader não terminou. Desative isto para voltar ao que o Priiloader iniciava antes.",
        "Una modifica a Priiloader non è finita. Disattiva questa opzione per ripristinare ciò che Priiloader avviava prima."),
    "RiftWii's copy of what Priiloader started before couldn't be read from the SD card, so nothing was changed.": (
        "No se pudo leer de la tarjeta SD la copia de RiftWii de lo que Priiloader iniciaba antes, así que no se cambió nada.",
        "Priiloaderが前に起動していたもののRiftWiiのコピーをSDカードから読めなかったので、何も変更していません。",
        "Não deu para ler do cartão SD a cópia do RiftWii do que o Priiloader iniciava antes, então nada foi mudado.",
        "Non è stato possibile leggere dalla scheda SD la copia di RiftWii di ciò che Priiloader avviava prima, quindi non è cambiato nulla."),
    "Changing Priiloader didn't finish, but the Wii still starts safely. Turn this off to put Priiloader back as it was.": (
        "El cambio en Priiloader no terminó, pero la Wii sigue arrancando sin problemas. Desactiva esto para dejar Priiloader como estaba.",
        "Priiloaderの変更が途中で止まりましたが、Wiiは問題なく起動します。オフにするとPriiloaderを元に戻します。",
        "A mudança no Priiloader não terminou, mas o Wii continua ligando sem problemas. Desative isto para deixar o Priiloader como estava.",
        "La modifica a Priiloader non è finita, ma la Wii si avvia comunque senza problemi. Disattiva questa opzione per riportare Priiloader com'era."),
    "Start RiftWii when the Wii turns on?": (
        "¿Iniciar RiftWii al encender la Wii?",
        "Wiiの電源を入れたらRiftWiiを起動しますか？",
        "Iniciar o RiftWii quando o Wii ligar?",
        "Avviare RiftWii quando si accende la Wii?"),
    "Priiloader will start RiftWii every time you turn on the Wii. To get to the Wii Menu, use the HOME Menu in RiftWii, or hold RESET while you turn on the Wii to open Priiloader.": (
        "Priiloader iniciará RiftWii cada vez que enciendas la Wii. Para ir al menú de Wii, usa el menú HOME de RiftWii, o mantén RESET al encender la Wii para abrir Priiloader.",
        "Wiiの電源を入れるたびに、PriiloaderがRiftWiiを起動します。Wiiメニューに行くには、RiftWiiのHOMEメニューを使うか、電源を入れるときにRESETを押し続けてPriiloaderを開いてください。",
        "O Priiloader vai iniciar o RiftWii toda vez que você ligar o Wii. Para ir ao Menu Wii, use o Menu HOME do RiftWii, ou segure RESET ao ligar o Wii para abrir o Priiloader.",
        "Priiloader avvierà RiftWii ogni volta che accendi la Wii. Per andare al menu Wii, usa il menu HOME di RiftWii, oppure tieni premuto RESET mentre accendi la Wii per aprire Priiloader."),
    "Changing Priiloader's settings...": (
        "Cambiando los ajustes de Priiloader...",
        "Priiloaderの設定を変更しています...",
        "Mudando as configurações do Priiloader...",
        "Modifica delle impostazioni di Priiloader..."),
})
KO.update({
    "Start at power-on": "전원을 켜면 시작",
    "Starts RiftWii when the Wii is turned on.": "Wii를 켜면 RiftWii를 시작해요.",
    "RiftWii can't read this Priiloader's settings. Update Priiloader, then try again.":
        "RiftWii가 이 Priiloader의 설정을 읽을 수 없어요. Priiloader를 업데이트한 뒤 다시 시도하세요.",
    "Priiloader starts another program now. Turning this on keeps a copy of it on the SD card, and turning it off puts it back.":
        "지금은 Priiloader가 다른 프로그램을 시작해요. 이 설정을 켜면 그 사본을 SD 카드에 보관하고, 끄면 되돌려 놓아요.",
    "When this is on, Priiloader starts the RiftWii on your SD card or USB drive as the Wii turns on, so updates apply right away.":
        "이 설정을 켜 두면 Wii를 켤 때 Priiloader가 SD 카드나 USB 드라이브에 있는 RiftWii를 시작하므로 업데이트가 바로 적용돼요.",
    "RiftWii couldn't write to the SD card, so nothing was changed.":
        "RiftWii가 SD 카드에 쓰지 못해서 아무것도 바꾸지 않았어요.",
    "RiftWii couldn't read Priiloader's files, so nothing was changed.":
        "RiftWii가 Priiloader의 파일을 읽지 못해서 아무것도 바꾸지 않았어요.",
    "On. Priiloader starts RiftWii the next time you turn on the Wii.":
        "켰어요. 다음에 Wii를 켜면 Priiloader가 RiftWii를 시작해요.",
    "Off. Priiloader starts what it started before.": "껐어요. Priiloader는 전과 같은 것을 시작해요.",
    "This needs the channel installer from RiftWii's download (apps/riftwii_channel) on the SD card.":
        "RiftWii 다운로드에 들어 있는 채널 설치 프로그램(apps/riftwii_channel)이 SD 카드에 있어야 해요.",
    "The channel installer on the SD card is damaged. Copy apps/riftwii_channel from RiftWii's download again.":
        "SD 카드의 채널 설치 프로그램이 손상됐어요. RiftWii 다운로드에서 apps/riftwii_channel을 다시 복사하세요.",
    "Priiloader hasn't saved its settings yet. Turn the Wii off and on once, then try again.":
        "Priiloader가 아직 설정을 저장하지 않았어요. Wii를 한 번 껐다 켠 뒤 다시 시도하세요.",
    "The Wii didn't let RiftWii change Priiloader. Start RiftWii from the Homebrew Channel, then try again.":
        "Wii가 RiftWii의 Priiloader 변경을 허용하지 않았어요. Homebrew Channel에서 RiftWii를 시작한 뒤 다시 시도하세요.",
    "The program Priiloader starts now couldn't be saved to the SD card, so nothing was changed.":
        "지금 Priiloader가 시작하는 프로그램을 SD 카드에 저장하지 못해서 아무것도 바꾸지 않았어요.",
    "RiftWii ran out of memory. Restart RiftWii, then try again.":
        "RiftWii의 메모리가 부족해요. RiftWii를 다시 시작한 뒤 다시 시도하세요.",
    "A change to Priiloader didn't finish. Turn this off to put back what Priiloader started before.":
        "Priiloader 변경이 끝나지 않았어요. 이 설정을 끄면 Priiloader가 전에 시작하던 것으로 되돌려요.",
    "RiftWii's copy of what Priiloader started before couldn't be read from the SD card, so nothing was changed.":
        "Priiloader가 전에 시작하던 것의 RiftWii 사본을 SD 카드에서 읽지 못해서 아무것도 바꾸지 않았어요.",
    "Changing Priiloader didn't finish, but the Wii still starts safely. Turn this off to put Priiloader back as it was.":
        "Priiloader 변경이 끝나지 않았지만 Wii는 문제없이 켜져요. 이 설정을 끄면 Priiloader를 원래대로 되돌려요.",
    "Start RiftWii when the Wii turns on?": "Wii를 켜면 RiftWii를 시작할까요?",
    "Priiloader will start RiftWii every time you turn on the Wii. To get to the Wii Menu, use the HOME Menu in RiftWii, or hold RESET while you turn on the Wii to open Priiloader.":
        "Wii를 켤 때마다 Priiloader가 RiftWii를 시작해요. Wii 메뉴로 가려면 RiftWii의 HOME 메뉴를 쓰거나, Wii를 켤 때 RESET을 누르고 있어 Priiloader를 여세요.",
    "Changing Priiloader's settings...": "Priiloader 설정을 바꾸는 중...",
})
FR.update({
    "Start at power-on": "Lancer à l'allumage",
    "Starts RiftWii when the Wii is turned on.": "Lance RiftWii quand la Wii s'allume.",
    "RiftWii can't read this Priiloader's settings. Update Priiloader, then try again.":
        "RiftWii ne peut pas lire les réglages de ce Priiloader. Mettez Priiloader à jour, puis réessayez.",
    "Priiloader starts another program now. Turning this on keeps a copy of it on the SD card, and turning it off puts it back.":
        "Priiloader lance un autre programme pour l'instant. Activer ceci en garde une copie sur la carte SD, et le désactiver le remet.",
    "When this is on, Priiloader starts the RiftWii on your SD card or USB drive as the Wii turns on, so updates apply right away.":
        "Quand ceci est activé, Priiloader lance le RiftWii de votre carte SD ou de votre stockage USB à l'allumage de la Wii : les mises à jour s'appliquent tout de suite.",
    "RiftWii couldn't write to the SD card, so nothing was changed.":
        "RiftWii n'a pas pu écrire sur la carte SD : rien n'a été changé.",
    "RiftWii couldn't read Priiloader's files, so nothing was changed.":
        "RiftWii n'a pas pu lire les fichiers de Priiloader : rien n'a été changé.",
    "On. Priiloader starts RiftWii the next time you turn on the Wii.":
        "Activé. Priiloader lancera RiftWii la prochaine fois que vous allumerez la Wii.",
    "Off. Priiloader starts what it started before.": "Désactivé. Priiloader lance ce qu'il lançait avant.",
    "This needs the channel installer from RiftWii's download (apps/riftwii_channel) on the SD card.":
        "Il faut l'installateur de la chaîne fourni avec RiftWii (apps/riftwii_channel) sur la carte SD.",
    "The channel installer on the SD card is damaged. Copy apps/riftwii_channel from RiftWii's download again.":
        "L'installateur de la chaîne sur la carte SD est endommagé. Recopiez apps/riftwii_channel depuis le téléchargement de RiftWii.",
    "Priiloader hasn't saved its settings yet. Turn the Wii off and on once, then try again.":
        "Priiloader n'a pas encore enregistré ses réglages. Éteignez et rallumez la Wii une fois, puis réessayez.",
    "The Wii didn't let RiftWii change Priiloader. Start RiftWii from the Homebrew Channel, then try again.":
        "La Wii n'a pas laissé RiftWii modifier Priiloader. Lancez RiftWii depuis la Chaîne Homebrew, puis réessayez.",
    "The program Priiloader starts now couldn't be saved to the SD card, so nothing was changed.":
        "Le programme que Priiloader lance pour l'instant n'a pas pu être enregistré sur la carte SD, donc rien n'a été modifié.",
    "RiftWii ran out of memory. Restart RiftWii, then try again.":
        "RiftWii n'a plus de mémoire. Redémarrez RiftWii, puis réessayez.",
    "A change to Priiloader didn't finish. Turn this off to put back what Priiloader started before.":
        "Une modification de Priiloader n'est pas allée au bout. Désactivez ceci pour remettre ce que Priiloader lançait avant.",
    "RiftWii's copy of what Priiloader started before couldn't be read from the SD card, so nothing was changed.":
        "La copie par RiftWii de ce que Priiloader lançait avant n'a pas pu être lue sur la carte SD : rien n'a été changé.",
    "Changing Priiloader didn't finish, but the Wii still starts safely. Turn this off to put Priiloader back as it was.":
        "La modification de Priiloader n'est pas allée au bout, mais la Wii démarre toujours sans problème. Désactivez ceci pour remettre Priiloader comme avant.",
    "Start RiftWii when the Wii turns on?": "Lancer RiftWii quand la Wii s'allume ?",
    "Priiloader will start RiftWii every time you turn on the Wii. To get to the Wii Menu, use the HOME Menu in RiftWii, or hold RESET while you turn on the Wii to open Priiloader.":
        "Priiloader lancera RiftWii à chaque allumage de la Wii. Pour aller au menu Wii, utilisez le menu HOME de RiftWii, ou maintenez RESET en allumant la Wii pour ouvrir Priiloader.",
    "Changing Priiloader's settings...": "Modification des réglages de Priiloader...",
})

T["USB {1} is listed but cannot be read. See session.log; try another USB enclosure."] = (
    "El USB {1} aparece, pero no se puede leer. Consulta session.log; prueba otra carcasa USB.",
    "USB {1}は接続されていますが読み取れません。session.logを確認し、別のUSBケースを試してください。",
    "O USB {1} aparece, mas não pode ser lido. Veja session.log; tente outro gabinete USB.",
    "USB {1} è presente ma non si può leggere. Vedi session.log; prova un altro contenitore USB.")
KO["USB {1} is listed but cannot be read. See session.log; try another USB enclosure."] = "USB {1}이(가) 표시되지만 읽을 수 없습니다. session.log를 확인하고 다른 USB 케이스를 사용해 보세요."
FR["USB {1} is listed but cannot be read. See session.log; try another USB enclosure."] = "Le stockage USB {1} est détecté mais illisible. Consultez session.log ; essayez un autre boîtier USB."

T["USB scanning is waiting for earlier requests. Try again later, or restart the console."] = (
    "La búsqueda USB espera solicitudes anteriores. Inténtalo más tarde o reinicia la consola.",
    "USBの検索は前のリクエストを待っています。後でもう一度試すか、本体を再起動してください。",
    "A busca USB aguarda pedidos anteriores. Tente mais tarde ou reinicie o console.",
    "La ricerca USB attende le richieste precedenti. Riprova più tardi o riavvia la console.")
KO["USB scanning is waiting for earlier requests. Try again later, or restart the console."] = "USB 검색이 이전 요청을 기다리고 있습니다. 나중에 다시 시도하거나 본체를 재시작하세요."
FR["USB scanning is waiting for earlier requests. Try again later, or restart the console."] = "La recherche USB attend les requêtes précédentes. Réessayez plus tard ou redémarrez la console."

T["libogc // USB storage request lifetime and interface reference."] = (
    "libogc // referencia de la gestión de solicitudes e interfaces de almacenamiento USB.",
    "libogc // USBストレージのリクエスト管理とインターフェースの参考。",
    "libogc // referência da gestão de pedidos e interfaces de armazenamento USB.",
    "libogc // riferimento per la gestione delle richieste e le interfacce di archiviazione USB.")
KO["libogc // USB storage request lifetime and interface reference."] = "libogc // USB 저장 장치 요청 관리와 인터페이스 참고 자료."
FR["libogc // USB storage request lifetime and interface reference."] = "libogc // référence pour la gestion des requêtes et les interfaces de stockage USB."

# The credits page's section headings (wii/menu/credits.txt): the "# " marks a heading.
netplay_credit = 'netslug-wii by MrBean35000vr and Chadderz: keeping games in sync over a network.'
T[netplay_credit] = (
    'netslug-wii de MrBean35000vr y Chadderz: cómo sincronizar juegos en red.',
    'MrBean35000vr と Chadderz の netslug-wii：ネットワークでゲームを同期する方法。',
    'netslug-wii de MrBean35000vr e Chadderz: como sincronizar jogos em rede.',
    'netslug-wii di MrBean35000vr e Chadderz: come sincronizzare i giochi in rete.',
)
KO[netplay_credit] = 'MrBean35000vr와 Chadderz의 netslug-wii: 네트워크에서 게임을 동기화하는 방법.'
FR[netplay_credit] = 'netslug-wii de MrBean35000vr et Chadderz : synchroniser les jeux en réseau.'
T['# Code in RiftWii'] = ('# Código en RiftWii', '# RiftWiiに含まれるコード', '# Código no RiftWii', '# Codice in RiftWii')
KO['# Code in RiftWii'] = '# RiftWii에 포함된 코드'
FR['# Code in RiftWii'] = '# Code dans RiftWii'
T['# Learned from'] = ('# Aprendido de', '# 参考にしたもの', '# Aprendido com', '# Appreso da')
KO['# Learned from'] = '# 참고한 자료'
FR['# Learned from'] = '# Appris de'
T['# Fonts, pictures and music'] = ('# Fuentes, imágenes y música', '# フォント、画像、音楽', '# Fontes, imagens e música', '# Caratteri, immagini e musica')
KO['# Fonts, pictures and music'] = '# 글꼴, 그림, 음악'
FR['# Fonts, pictures and music'] = '# Polices, images et musique'
T['# Translations'] = ('# Traducciones', '# 翻訳', '# Traduções', '# Traduzioni')
KO['# Translations'] = '# 번역'
FR['# Translations'] = '# Traductions'
T['# Game names, covers and cheats'] = ('# Nombres de juegos, carátulas y trucos', '# ゲーム名、カバー、チート', '# Nomes de jogos, capas e trapaças', '# Nomi dei giochi, copertine e trucchi')
KO['# Game names, covers and cheats'] = '# 게임 이름, 표지, 치트'
FR['# Game names, covers and cheats'] = '# Noms des jeux, jaquettes et codes de triche'
T['# The GNU General Public License, version 3'] = ('# La Licencia Pública General de GNU, versión 3', '# GNU一般公衆利用許諾書 第3版', '# A Licença Pública Geral GNU, versão 3', '# La GNU General Public License, versione 3')
KO['# The GNU General Public License, version 3'] = '# GNU 일반 공중 사용 허가서 버전 3'
FR['# The GNU General Public License, version 3'] = '# La Licence publique générale GNU, version 3'

T["USB {1} has no storage connection supported by this Wii. Try another USB enclosure."] = (
    "El USB {1} no ofrece una conexión de almacenamiento compatible con esta Wii. Prueba otra carcasa USB.",
    "USB {1}にはこのWiiで使えるストレージ接続がありません。別のUSBケースを試してください。",
    "O USB {1} não oferece uma conexão de armazenamento compatível com este Wii. Tente outro gabinete USB.",
    "USB {1} non offre una connessione di archiviazione supportata da questa Wii. Prova un altro contenitore USB.")
KO["USB {1} has no storage connection supported by this Wii. Try another USB enclosure."] = "USB {1}에 이 Wii가 지원하는 저장 장치 연결이 없습니다. 다른 USB 케이스를 사용해 보세요."
FR["USB {1} has no storage connection supported by this Wii. Try another USB enclosure."] = "USB {1} ne propose pas de connexion de stockage compatible avec cette Wii. Essayez un autre boîtier USB."
T["USB {1} uses unsupported sector sizes. Game files need 512-byte sectors."] = (
    "El USB {1} usa sectores no compatibles. Los juegos necesitan sectores de 512 bytes.",
    "USB {1}のセクターサイズには対応していません。ゲームファイルには512バイトのセクターが必要です。",
    "O USB {1} usa setores não compatíveis. Os jogos precisam de setores de 512 bytes.",
    "USB {1} usa settori di dimensioni non supportate. I giochi richiedono settori da 512 byte.")
KO["USB {1} uses unsupported sector sizes. Game files need 512-byte sectors."] = "USB {1}의 섹터 크기는 지원되지 않습니다. 게임 파일에는 512바이트 섹터가 필요합니다."
FR["USB {1} uses unsupported sector sizes. Game files need 512-byte sectors."] = "USB {1} utilise des tailles de secteur non prises en charge. Les jeux exigent des secteurs de 512 octets."

# "Controllers act as" on Default: USB controllers as Classic Controllers.
T["USB: Classic"] = ("USB: Clásico", "USB: クラシック", "USB: Clássico", "USB: Tradizionale")
KO["USB: Classic"] = "USB: 클래식"
FR["USB: Classic"] = "USB : Classique"
_USB_CLASSIC_HELP = "USB controllers play as Classic Controllers; the GameCube adapter's controllers don't change. In a game that takes only GameCube controllers, pick GameCube controller to play USB controllers as GameCube controllers."
T[_USB_CLASSIC_HELP] = (
    "Los mandos USB funcionan como Mando Clásico; los mandos del adaptador de GameCube no cambian. En un juego que solo acepta mandos de GameCube, elige Mando de GameCube para que los mandos USB funcionen como mandos de GameCube.",
    "USBコントローラはクラシックコントローラとして使えます。ゲームキューブアダプターにつないだコントローラは変わりません。ゲームキューブコントローラにしか対応していないゲームでは、「ゲームキューブコントローラ」を選ぶとUSBコントローラがゲームキューブコントローラとして使えます。",
    "Os controles USB funcionam como Classic Controller; os controles do adaptador de GameCube não mudam. Num jogo que só aceita controles do GameCube, escolha Controle do GameCube para que os controles USB funcionem como controles do GameCube.",
    "I controller USB funzionano come Controller tradizionale; i controller dell'adattatore GameCube non cambiano. In un gioco che accetta solo controller GameCube, scegli Controller GameCube per usare i controller USB come controller GameCube.")
KO[_USB_CLASSIC_HELP] = "USB 컨트롤러는 클래식 컨트롤러로 작동하며, 게임큐브 어댑터의 컨트롤러는 그대로입니다. 게임큐브 컨트롤러만 지원하는 게임에서는 게임큐브 컨트롤러를 고르면 USB 컨트롤러를 게임큐브 컨트롤러로 쓸 수 있습니다."
FR[_USB_CLASSIC_HELP] = "Les manettes USB jouent comme une Manette Classique ; les manettes de l'adaptateur GameCube ne changent pas. Dans un jeu qui n'accepte que les manettes GameCube, choisissez Manette GameCube pour que les manettes USB jouent comme des manettes GameCube."

# Wii Menu sounds or music turned on in Settings when MEM2 is short: they load
# at the next start instead.
T["The Wii Menu sounds start the next time RiftWii starts."] = (
    "Los sonidos del menú de Wii empezarán la próxima vez que se inicie RiftWii.",
    "Wiiメニューの効果音は、次にRiftWiiを起動したときから使われます。",
    "Os sons do menu do Wii começam na próxima vez que o RiftWii for iniciado.",
    "I suoni del menu Wii partiranno al prossimo avvio di RiftWii.")
KO["The Wii Menu sounds start the next time RiftWii starts."] = "Wii 메뉴 효과음은 다음에 RiftWii를 시작할 때부터 사용됩니다."
FR["The Wii Menu sounds start the next time RiftWii starts."] = "Les sons du menu Wii seront utilisés au prochain démarrage de RiftWii."
T["The Wii Menu music starts the next time RiftWii starts."] = (
    "La música del menú de Wii empezará la próxima vez que se inicie RiftWii.",
    "Wiiメニューの音楽は、次にRiftWiiを起動したときから流れます。",
    "A música do menu do Wii começa na próxima vez que o RiftWii for iniciado.",
    "La musica del menu Wii partirà al prossimo avvio di RiftWii.")
KO["The Wii Menu music starts the next time RiftWii starts."] = "Wii 메뉴 음악은 다음에 RiftWii를 시작할 때부터 재생됩니다."
FR["The Wii Menu music starts the next time RiftWii starts."] = "La musique du menu Wii sera jouée au prochain démarrage de RiftWii."


if __name__ == "__main__":
    main()

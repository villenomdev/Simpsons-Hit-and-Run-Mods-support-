[English](README.md) | [Português](README.pt-BR.md) | [Español](README.es.md) | [Italiano](README.it.md) | [Deutsch](README.de.md) | [简体中文](README.zh-CN.md) | [العربية](README.ar.md)

# The Simpsons: Hit & Run — Suporte a Mods no Android 🍩

Um port para Android de *The Simpsons: Hit & Run* com suporte nativo a mods de PC.

Springfield está aberta para negócios: instale o APK universal, traga a sua própria cópia do jogo de PC, coloque um mod na pasta `mods` e selecione-o no jogo. Não é preciso launcher no computador, DLL injetada nem escavar o `Android/data`.

Só o **APK universal** é publicado. Ele contém as bibliotecas `arm64-v8a` e `armeabi-v7a`, então o mesmo download funciona em celulares modernos de 64 bits e em aparelhos mais antigos de 32 bits.

## O que este port faz

Os mods de PC foram feitos para o Windows e, em muitos casos, para recursos fornecidos pelo Lucas' Mod Launcher. Este projeto implementa as partes importantes desse ambiente diretamente no motor para Android, em vez de tentar rodar código de Windows no celular.

Entre os destaques:

- **Pastas de mod e arquivos `.lmlm`** — coloque qualquer um dos dois na pasta `mods`.
- **Suporte a CustomFiles** — substituições por arquivos soltos, redirecionamentos de caminho, `AdditionalFiles` e busca de arquivos sem diferenciar maiúsculas de minúsculas sobre os arquivos `.rcf` originais.
- **Suporte a Lua** — `CustomFiles.lua`, configurações do mod, PathHandlers, arquivos gerados e os scripts usados pelos mods compatíveis.
- **CustomText** — títulos de missão, briefings, objetivos, popups e mensagens de falha vêm do mod, em vez de texto vanilla vazando para Springfield.
- **Áudio e diálogos personalizados** — vozes, sons de carros, música e arquivos Ogg Vorbis do mod são carregados a partir dele.
- **Lojas e interiores personalizados** — vendedores do mod, conversas de loja, centros de interior, prompts de saída e controle do jogador restaurado depois de entrar em um interior.
- **Prévias 3D nas cabines telefônicas** — os carros do mod aparecem como perfis laterais 3D de verdade no pedestal, em vez de carcaças pretas vazias.
- **Limites personalizados** — limites compatíveis, como o pool de veículos, podem ser aumentados pelo mod; missões longas não ficam mais restritas ao antigo teto de 25 etapas.
- **Scripts de missão** — objetivos, condições, checkpoints, gatilhos e outros comandos adicionais usados pelos mods de PC.
- **Suporte a menus** — frontends de mod, fundos estáticos da câmera do menu e `NoMainMenuCameraAnimations` são tratados pelo motor.
- **Correções de renderização** — reflexos do ambiente na pintura dos carros e cores de material que continuam corretas em cenas escuras. O Mayor Quimby voltou a ser amarelo, como a natureza pretendia.
- **Safe Frontend** — se o menu de um mod se comportar mal, o jogo pode usar o menu original completo, mantendo o resto do mod ativo.
- **gamelog de diagnóstico** — registros detalhados para rastrear arquivos ausentes, comandos de script desconhecidos, etapas de missão, travamentos e outros problemas de mod.

Este ainda é um port experimental. Ele é testado com mods de verdade em hardware de verdade, mas cada mod é o seu próprio pequeno acidente de trânsito esperando para acontecer.

## Antes de começar

Você precisa de:

1. O APK universal da release mais recente.
2. A sua própria cópia da versão de PC de *The Simpsons: Hit & Run*.
3. Uma pasta de mod ou um arquivo `.lmlm`, se quiser jogar com mods.

Nenhum asset do jogo está incluído neste repositório nem no APK. Você precisa fornecer os arquivos da sua própria cópia do jogo.

## Instalação

### 1. Instale o APK

Baixe o APK universal em **Releases** e instale-o no seu aparelho Android.

### 2. Abra o jogo uma vez

Abra o jogo e conceda a permissão de armazenamento que ele pedir.

### Por que você não precisa mexer no `Android/data`

Nas versões mais novas do Android, a pasta privada de cada app em `Android/data/` é bloqueada: os gerenciadores de arquivos não podem navegar livremente nem copiar arquivos para a pasta de outro app ali, o que torna doloroso instalar arquivos do jogo e mods. Este port evita essa pasta por completo.

Em vez disso, ele pede a permissão de **acesso a todos os arquivos** (`MANAGE_EXTERNAL_STORAGE`). Com essa permissão concedida, o jogo lê e grava em uma pasta normal e visível no armazenamento interno compartilhado, `Internal storage/Simpsons Hit and Run/`, que qualquer gerenciador de arquivos pode abrir. Os arquivos do jogo, os mods, a configuração, os saves e o `gamelog.txt` ficam todos lá, então você pode copiá-los, substituí-los e fazer backup deles como qualquer outra pasta do celular. Não é preciso root, computador nem escavar pastas restritas do `Android/data`.

Se você negar a permissão, o jogo não conseguirá alcançar essa pasta, então conceda-a antes de copiar os arquivos do jogo.

O jogo cria esta estrutura:

```text
/storage/emulated/0/Simpsons Hit and Run/
├── files/                    <- original PC game files
├── mods/                     <- mod folders and .lmlm files
└── Simpsons_configuration/
    └── Simpsons_configuration.txt
```

Na maioria dos gerenciadores de arquivos, `/storage/emulated/0/` aparece simplesmente como **Internal storage** (armazenamento interno), então procure por:

```text
Internal storage/Simpsons Hit and Run/
```

### 3. Copie os arquivos originais do jogo

Copie os assets da sua cópia de PC para:

```text
/storage/emulated/0/Simpsons Hit and Run/files/
```

Isso inclui os arquivos `.rcf` e pastas como `movies/`, por exemplo:

```text
files/
├── art.rcf
├── dialog.rcf
├── missions.rcf
├── music.rcf
├── scripts.rcf
├── sound.rcf
└── movies/
```

O conjunto exato de arquivos pode variar conforme a release e o idioma. Copie os dados do jogo do jeito que vieram da sua instalação de PC.

### 4. Adicione um mod

Coloque uma pasta de mod ou um arquivo `.lmlm` em:

```text
/storage/emulated/0/Simpsons Hit and Run/mods/
```

Exemplos:

```text
mods/
├── Cops in Springfield/
│   ├── Meta.ini
│   └── CustomFiles/
└── Some Law Enforcement Mod.lmlm
```

Não enterre o mod dentro de pastas extras. Em um mod extraído, o `Meta.ini` e o `CustomFiles` dele devem estar diretamente dentro da pasta do próprio mod.

### 5. Selecione o mod no jogo

1. Abra o jogo.
2. Abra **Options → Mods**.
3. Selecione o mod que você quer jogar.
4. Feche e reabra o jogo.

A reinicialização importa. Os mods substituem menus, scripts, missões, sons e outros dados enquanto o jogo carrega, então o mod selecionado precisa de um começo novo para carregar por completo.

Colocar um mod na pasta `mods` não o ativa por si só. Selecione **None / Vanilla** em **Options → Mods** e reinicie quando quiser o jogo original de novo. Vanilla significa vanilla de verdade: nenhum arquivo é tirado das pastas de mod.

## Safe Frontend

Alguns mods substituem o menu principal inteiro. Se o menu de um mod estiver quebrado, em branco ou travar antes de você conseguir chegar às opções, ative o Safe Frontend.

Abra:

```text
/storage/emulated/0/Simpsons Hit and Run/Simpsons_configuration/Simpsons_configuration.txt
```

Defina:

```ini
safe_frontend=true
```

Depois reinicie o jogo.

Com o Safe Frontend ativado, o menu original é usado como um todo coerente, enquanto a gameplay do mod selecionado continua ativa. Como a árvore completa de assets do menu é ignorada, ajustes de menu e de HUD fornecidos por esses assets também são ignorados.

Volte para `false` e reinicie para usar o menu do próprio mod de novo.

## Solução de problemas

### O jogo não encontra os arquivos originais

Confira se os arquivos `.rcf` estão diretamente dentro de:

```text
/storage/emulated/0/Simpsons Hit and Run/files/
```

Eles não devem estar dentro de outra pasta `files` aninhada.

### O mod não aparece em Options → Mods

Confira se a pasta do mod ou o arquivo `.lmlm` está diretamente dentro de:

```text
/storage/emulated/0/Simpsons Hit and Run/mods/
```

Em um mod extraído, abra a pasta dele e confirme que o `Meta.ini` está lá. Se você vir outra pasta com o mesmo nome do mod dentro dela, provavelmente o mod foi extraído um nível fundo demais.

### O mod foi selecionado, mas nada mudou

Feche o jogo por completo e reabra-o. Selecionar um mod não recarrega os menus, scripts e missões que já estão na memória.

### O menu está quebrado ou o jogo fecha imediatamente

Ative `safe_frontend=true` como descrito acima e reinicie. Se o jogo então chegar ao menu original, o problema está nos assets de frontend do mod ou em suporte de frontend que ainda não foi implementado.

### Uma missão se comporta de forma estranha ou o jogo trava

Ative o gamelog, reproduza o problema e inspecione:

```text
/storage/emulated/0/Simpsons Hit and Run/gamelog.txt
```

O gamelog pode ser ativado nas opções do jogo ou definindo isto em `Simpsons_configuration.txt`:

```ini
enable_gamelog=true
```

Ele registra a configuração ativa, as etapas da missão, arquivos ausentes, comandos de script desconhecidos, erros de Lua e informações de travamento. Ao relatar um problema, inclua o gamelog da mesma sessão, o nome e a versão do mod e uma descrição curta de exatamente onde aconteceu. Uma captura de tela ou um vídeo do momento ajuda mais do que um relato dramático do boletim da polícia de Springfield.

## Limitações

Nem todo recurso do Lucas' Mod Launcher está implementado ainda.

Em particular:

- DLLs de Windows e hooks de memória x86 não rodam no Android. O comportamento deles precisa ser reimplementado no motor.
- Alguns hacks envolvendo personagens personalizados, tráfego, ações de gatilho, animações, missões bônus, comportamento de estradas, estatísticas e limites internos adicionais estão incompletos ou não implementados.
- Um mod pode carregar e ainda falhar depois, quando uma missão usar um recurso que o port ainda não suporta.
- Não há garantia de que um mod funcione só porque funciona no PC. A compatibilidade melhora à medida que mais mods de verdade são testados e os recursos que faltam no motor são implementados de forma geral, em vez de remendados um mod por vez.

Se um mod falhar, o gamelog é o melhor lugar para começar. Em geral, ele mostra se o problema é um arquivo ausente, um comando desconhecido, um objetivo ou condição não suportado, ou um travamento no motor.

## Mods testados com sucesso

A release atual foi testada no aparelho com:

- **Cops in Springfield** — missões, texto e vozes personalizados, lojas, prévias nas cabines telefônicas, interiores, caminhos de retry e gameplay.
- **Some Law Enforcement** — menu personalizado, carregamento de New Game, missões, diálogos e gameplay.
- **Hell Inspector's Mod of Stupidity** — um mod de missões completo, jogado no aparelho até a missão final, com passageiros, áreas customizadas e caminhos de retry. Também roda junto com o mod de trilha sonora dele como segundo mod ativo.
- **Mods de skin em geral** — mods de skin de personagem carregam e aparecem no jogo como esperado.

Outros mods podem funcionar, especialmente se usarem os mesmos recursos padrão, mas nem todos foram testados.

## Mods cifrados: por que este port não consegue rodá-los

Alguns mods de PC são distribuídos **cifrados**. Os autores usam a proteção oferecida pelo Lucas' Mod Launcher, do Donut Team (chamada `EncryptionSupport`): os arquivos do mod vêm embaralhados, como uma caixa trancada, e só o launcher oficial no PC tem a chave e o mecanismo para abrir essa caixa enquanto o jogo roda.

Este port Android não tem essa chave e não vai tentar quebrar nem contornar a cifra. Essa proteção existe porque o autor a escolheu, e respeitá-la faz parte de respeitar o trabalho do autor. Sem a chave, o port simplesmente não consegue ler as missões, os scripts nem os arquivos do mod — não há nada dentro da caixa que ele possa abrir.

Então, quando você seleciona um mod cifrado, o port detecta a cifra, mostra um aviso curto e devolve aquele slot de mod ao Vanilla, em vez de fechar ou ficar repetindo o aviso a cada abertura. O outro slot de mod, se você usar um, continua funcionando.

Um exemplo real: **Operation Think of the Children** é um mod cifrado e é recusado exatamente assim.

O que você pode fazer?

- Usar mods distribuídos sem cifra — a maioria dos mods é assim.
- Se um mod que você adora é cifrado, pedir ao autor uma versão sem cifra para outras plataformas. Só o autor pode decidir isso.

## Créditos

- Ports originais para consoles Nintendo Switch e PS Vita: [ZenoArrows/The-Simpsons-Hit-and-Run](https://github.com/ZenoArrows/The-Simpsons-Hit-and-Run)
- Base do port para Android: [Carlox33/The-Simpsons-Hit-and-Run-Android](https://github.com/Carlox33/The-Simpsons-Hit-and-Run-Android)
- Suporte nativo a mods no Android, correções do motor, tratamento de armazenamento e desenvolvimento contínuo: este repositório.

Obrigado também aos autores de mods cujo trabalho expõe as peças que faltam. Cada missão quebrada em Springfield ensina algo novo ao motor.

## Contribuindo

Testes, relatos de bugs e contribuições de código são bem-vindos.

Para um relato de bug útil, inclua:

- Modelo do aparelho e versão do Android
- Versão do APK
- Nome e versão do mod
- Se o Safe Frontend estava ativado
- O que você estava fazendo quando o problema aconteceu
- O `gamelog.txt` da mesma sessão
- Uma captura de tela ou vídeo, se possível

Por favor, não envie assets originais do jogo nem arquivos de mod protegidos por direitos autorais, a menos que você tenha o direito de compartilhá-los.

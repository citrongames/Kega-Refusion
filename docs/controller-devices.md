# Контроллеры и J-Cart — 0.19.1

## Подключение

| Система | Устройство | Допустимое подключение |
| --- | --- | --- |
| Mega Drive / Sega CD | Геймпад с 3 или 6 кнопками | Порт 1, порт 2, порты адаптеров и J-Cart |
| Mega Drive / Sega CD | Mega Drive Mouse | Обычный порт 1 или 2; две независимые мыши поддерживаются |
| Mega Drive / Sega CD | Menacer | Порт 2 |
| Mega Drive / Sega CD | Justifier | Порт 2; второй пистолет в цепочке первого |
| Master System / Mark III / PBC | Геймпад | Порт 1, порт 2, Master Tap |
| Master System / Mark III / PBC | Light Phaser, Paddle, Sports Pad | Обычный порт 1 или 2 |
| Game Gear / SG-1000 | Штатное управление | Без перечисленных дополнительных устройств |

В этой версии при использовании многопортового адаптера интерфейс предлагает только геймпады для всей выбранной схемы. Это ограничение реализации смешанных схем, а не утверждение, что любая такая комбинация невозможна на оригинальном оборудовании.

J-Cart включается автоматически по распознанному картриджу. Его два геймпада идут после внешних портов: P3–P4 без адаптера; P6–P7 с одним Team Player; P5–P6 с 4 Way Play. При паре Justifier без адаптера J-Cart занимает P4–P5. Два Team Player вместе с J-Cart требуют 10 устройств, превышая предел ядра в 8: такая комбинация недоступна; сохранённое предпочтение адаптера вернётся при следующей обычной игре. Порты J-Cart не предлагаются как универсальные разъёмы для мышей или пистолетов.

## Управление

Для мыши доступны движение указателя по области игры либо левый аналоговый стик. Скорость управления стиком регулируется от 25% до 400%. Движение указателя переводится в относительные координаты игры. Общая настройка «Захватывать мышь» включена по умолчанию: клик по изображению захватывает мышь и скрывает системную стрелку; первый клик не передаётся игре. Esc, потеря фокуса, открытие настроек или смена устройства освобождают мышь. В полноэкранном режиме следующий Esc открывает меню. При выключенной галочке сохраняется свободный режим указателя. По умолчанию левая, правая и средняя кнопки мыши соответствуют A, B и C; Start назначается отдельно.

Для Paddle положение стика либо свободного указателя по горизонтали задаёт угол ручки от 0 до 255. В режиме захвата относительное движение мыши изменяет виртуальное положение ручки и останавливается на её крайних положениях. Пистолеты используют такой же захват с виртуальным прицелом; небольшой запас за краем сохраняет возможность выстрела вне экрана для перезарядки. Две физические кнопки Paddle соединены параллельно и имеют одно назначение. По умолчанию используется левая кнопка мыши. Одна физическая мышь управляет одним выбранным устройством; второе можно назначить на стик, в сети у каждого участника своя мышь.

## Сеть, запись и перемотка

Хост задаёт аппаратную схему. Клиенты получают её вместе с состоянием игры; их локальные назначения кнопок сохраняются. В лобби роли подписаны по устройству и порту, включая два разъёма J-Cart. Для геймпадов источник — локальные назначения P1, для указательных устройств — первое подключённое устройство соответствующего типа. Несколько участников могут управлять одной ролью: кнопки объединяются, относительное движение мышей складывается с ограничением диапазона, для абсолютных координат применяется стабильный приоритет участника.

Относительное движение мыши расходуется только когда сетевой кадр принял ввод. Очередь движения ограничена, сброс фокуса отменяет накопленный ввод. На кадр не создаются дополнительные объекты или файловые записи.

Протокол сети — 5. Размер вклада участника остаётся 7 байт, канонический ввод кадра — 40 байт. Запись управления остаётся формата v2; старый v1 читается. Координаты существующего поля ввода используются по типу устройства: прицел, относительное движение мыши или абсолютное положение Paddle.

Нативное состояние ядра дополнено необязательным блоком протоколов устройств размером 128 байт внутри уже выделенного буфера: фазы геймпадов, адаптеров, мышей, Paddle и пистолетов. Размер нативного состояния не увеличен. Поля записаны явно, без указателей, padding и зависимости от Windows/Linux. Старые состояния без блока принимаются с прежним сбросом фаз. Версионный контракт ядра обновлён; несовпадение версии старой записи остаётся предупреждением и не блокирует воспроизведение.

## Иллюстрации и источники

Новые изображения `mouse.png` и `paddle.png`, а также правки семи старых изображений выполнены встроенным Imagegen. Justifier сохранён: логотипа SEGA в нём не было. Запросы и происхождение материалов: [controller-art-prompts.json](controller-art-prompts.json). Рабочие файлы — `assets/controllers`, изображения 1536×1024 с прозрачностью.

Аппаратные ориентиры: код Genesis Plus GX в закреплённой зависимости, [протокол Mega Mouse](https://plutiedev.com/mouse), [Paddle](https://www.smspower.org/Development/Paddle). [Результаты конкретных проверок](controller-devices-verification.json) сохранены отдельно; поддержка устройства не означает прохождение всех коммерческих игр.

## Обновление 0.19.1

Страница управления уплотнена; статические обучающие абзацы убраны. При стандартном окне 1100×720 внешняя прокрутка не нужна для проверенных геймпада с шестью кнопками, Mouse, Paddle, Menacer, Justifier и Light Phaser; таблица шестикнопочного геймпада также помещается целиком. На меньшем экране или при увеличенном системном шрифте прокрутка остаётся доступной. Ошибки применения выводятся у кнопок окна вне прокрутки; автоматически выбираются конфликтующие система, игрок и вкладка.

Захват на Windows/X11 использует Qt grab и возврат скрытого указателя в центр; на Wayland — стандартные relative-pointer и pointer-constraints с отдельным указателем. На Qt 6.4 соединение Wayland берётся через QPA, а доступная мышь определяется по возможностям устройств Wayland. Начиная с Qt 6.5 используются публичные интерфейсы Qt. После освобождения накопленное движение и нажатия сбрасываются. Отключённая галочка возвращает прежний свободный режим. При отсутствии поддержки захвата оконной системой выводится краткое сообщение. Для сборки Wayland backend нужны wayland-client, wayland-protocols и wayland-scanner; бинарный Linux-архив собран с ними.

Проверки 0.19.1: `osd_tests --pointer-only` — свободный/захваченный ввод Mouse, Paddle и пистолета, активационный клик, кнопки, Esc, потеря фокуса, выход указателя, крайние координаты; `debug_menu_tests ROOT --controls-layout` — настоящее окно настроек, отсутствие прокрутки и постоянно видимая ошибка применения с выбором конфликтующего порта. Обе проверки выполнены через Qt offscreen, без захвата Windows рабочего стола. Windows и Linux собраны; нативный захват на живом Wayland compositor отдельно не проверялся.


## Controls usability (0.20.2)

Settings present the system and adapter first, input capture/background preferences next,
then tabs for the available logical ports with Commands last. The commands page identifies
which port's physical-pad commands are being edited. The settings section and controls
profile/port/tab selection survive closing the dialog in memory only, and reset on app exit.
Draft binding changes still require OK; Cancel does not save mappings.

Double-clicking a diagram button or mapping row starts capture. Selection is red and the
visible footer shows capture feedback in green, errors in red. Reassignment replaces the
conflicting binding within the edited player and profile, including automatic pad mappings
and command bindings; other players can still intentionally share a keyboard/gamepad.

Capture arms each physical control independently. Inputs already held at entry are ignored
until released; a held or drifting axis no longer blocks a new button. A centered stick can
move directly from one extreme to its opposite between polls without losing that wizard
step. Axis state is sampled only by the existing capture polling and vectors are reused;
there are no new timers, file writes or allocations in normal gameplay.


## Sports Pad and mouse speed (2026-12-02)

Select **Sports Pad** on either ordinary Master System port in Controls. Movement
can use the physical mouse (with the existing capture/Esc behaviour) or the left
stick. Buttons 1/2 default to left/right mouse; console Pause stays a separate
binding. Two Sports Pads have independent state. Adapters still accept ordinary
pads only. The settings artwork and compact OSD share the trackball/right,
buttons/left layout. Lua identifies the device as `sportspad`.

**Mouse speed** is independently configurable for MD Mouse, Sports Pad and the
Pico profile, 25–400%, default 100%. The existing stick-speed setting remains
separate. Pico applies it only to relative mouse accessories, not absolute pen
coordinates. Scaling occurs before input recording/network transmission; peers
and playback receive the already sampled motion, without scaling it again.

The core now receives relative trackball movement instead of treating a centred
analog stick as an absolute byte. Relative Sports transactions latch signed X/Y
motion and clear the accumulated movement on acquisition. The self-clocked
absolute Sports protocol sends coordinates and button/phase flags. Selection
follows TH traffic, without ROM names/checksums. This is a high-level protocol
model, not a dump of the controller MCU: the five absolute phases are approximated
as equal intervals (~238 us total), and constant-low TH after a three-second idle
grace selects absolute mode. The mechanical Control/8-way compatibility switch
is not modelled; select the normal pad for ordinary games.

Protocol reference: [JoppyFurr's physical-controller measurements](https://www.smspower.org/forums/20657-SportsPadInvestigation).
[MAME's Sports Pad notes](https://github.com/mamedev/mame/blob/master/src/devices/bus/sms_ctrl/sportsjp.cpp)
describe a separate **ROM bug** in Sports Pad Soccer's player-2 absolute-mode
routine at $12D1; this implementation does not patch that cartridge.

Both pads and the oscillator occupy 24 previously reserved bytes in the existing
128-byte input trailer; native save size stays unchanged. There are no additional
threads, timers, queues or per-frame allocations. Device callbacks only run when
Sports Pad is connected; controller artwork loads only when the selected device
changes, while the OSD uses the existing changed-input cache.

Targeted checks: original two-port relative/absolute ROM probes, button routing,
no repeated relative motion, native restore, movie playback and rewind; Lua input
example; compact settings and OSD caching; existing two-process multitap/GGPO
routing regression. Real-game checks reached live play in Great Ice Hockey
(Japan/USA), Sports Pad Football (USA) and Sports Pad Soccer (Japan), with matching
video/audio after state restore. These are gameplay samples, not full matches or
a new Windows/Linux network playthrough. Windows interactive testing remains
with the user. Details and before/after measurements are in
[sportspad-verification.json](sportspad-verification.json).

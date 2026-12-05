# 소리 출처 (모두 CC0 1.0, 상업·비상업 이용 가능, 출처 표기 의무 없음)

FerrialDrive(`samples/sound_effects/*_sources.json`) 방식과 같이 freesound 공개 HQ MP3 미리듣기(또는
OpenGameArt 원본)를 받아, Windows Media Foundation으로 디코딩한 뒤 다음만 했다.
효과음은 22.05 kHz 모노 16-bit 변환, 앞부분 정렬, 길이 자르기, 끝 페이드, 정규화를 거쳤다.
엔진 루프는 가운데 구간을 잘라 끝과 처음을 교차 페이드했다.
배경음은 22.05 kHz 스테레오로 바꾸고 끝 1.5 s를 처음과 교차 페이드해 반복 재생 이음새를 없앴다.

| 파일 | 원본 | 작성자 | 사용 구간 |
|---|---|---|---|
| bgm.wav | https://freesound.org/people/Seth_Makes_Sounds/sounds/713035/ (Some Game Music [120bpm]) | Seth_Makes_Sounds | 전체, 끝 1.5 s 교차 페이드 |
| engine_loop.wav | https://freesound.org/people/ReadeOnly/sounds/186934/ (engine4_loop) | ReadeOnly | 가운데 4.4 s, 0.35 s 교차 페이드 |
| accel_rev.wav | https://freesound.org/people/EwanPenman11/sounds/659544/ (Turbo Spooling and Blow Off) | EwanPenman11 | 첫 2.0 s |
| cannon_fire.wav | https://freesound.org/people/GaryQ/sounds/127845/ (Tank fire Mixed) | GaryQ | 첫 1.5 s |
| mega_fire.wav | https://freesound.org/people/el_boss/sounds/853281/ (Deep Boom Heavy Cannon Fire) | el_boss | 첫 2.4 s |
| shell_hit.wav | https://freesound.org/people/Markozz/sounds/334420/ (MetalHit1_boom) | Markozz | 첫 0.9 s |
| ram_crash.wav | https://freesound.org/people/qubodup/sounds/151624/ (Clank Car Crash Collision) | qubodup | 전체 0.55 s |
| explosion.wav | https://freesound.org/people/Evan%20Cruder/sounds/160798/ | Evan Cruder | 첫 2.4 s |
| explosion_big.wav | https://freesound.org/people/felix.blume/sounds/251401/ | felix.blume | 첫 2.6 s |
| missile_launch.wav | https://freesound.org/people/Kinoton/sounds/347163/ | Kinoton | 첫 1.3 s |
| wall_thud.wav | https://freesound.org/people/Nox_Sound/sounds/569555/ | Nox_Sound | 첫 0.6 s |
| mega_charge.wav | https://freesound.org/people/dpren/sounds/440147/ | dpren | 첫 1.4 s |
| dash_whoosh.wav | https://opengameart.org/content/air-whoosh | OpenGameArt (CC0) | 첫 0.9 s |

"첫"은 원본에서 처음으로 최대 음량의 12%를 넘는 지점부터 잰 길이다.

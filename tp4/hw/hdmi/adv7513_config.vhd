-- adv7513_config.vhd
-- Configure le transmetteur HDMI ADV7513 de la DE10-Nano par I2C au démarrage.
--
-- Séquence : attente d'alimentation, puis écriture de la table de registres
-- (reprise de I2C_HDMI_Config.v). Une écriture non acquittée est recommencée.
-- Quand la table est terminée, `ready` passe à '1'.
-- Si l'ADV7513 lève son interruption (hdmi_tx_int à '0', ex. : branchement du
-- câble), la table est réécrite (le registre 0x96 acquitte l'interruption).
--
-- Configuration : entrée RGB 4:4:4 24 bits, synchros séparées, sortie RGB, mode HDMI.
-- Le dernier registre écrit (0x3C) donne le VIC (code de format vidéo CEA-861) de
-- l'infoframe AVI : 4 = 720p60, 3 = 480p60. Les autres registres ne dépendent pas
-- de la résolution.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity adv7513_config is
    generic (
        CLK_FREQ       : positive := 50_000_000;
        I2C_FREQ       : positive := 100_000;
        -- Code de format vidéo CEA-861 envoyé dans l'infoframe AVI (4 = 720p60, 3 = 480p60)
        VIC            : natural range 0 to 63 := 4;
        -- Délai avant la 1re transaction (1 ms à 50 MHz)
        STARTUP_CYCLES : natural  := 50_000
    );
    port (
        clk         : in    std_logic;
        reset_n     : in    std_logic;
        hdmi_tx_int : in    std_logic;      -- interruption de l'ADV7513, active à l'état bas
        ready       : out   std_logic;      -- '1' : configuration terminée

        i2c_scl     : inout std_logic;      -- HDMI_I2C_SCL
        i2c_sda     : inout std_logic       -- HDMI_I2C_SDA
    );
end entity;

architecture rtl of adv7513_config is

    constant ADV7513_ADDR : std_logic_vector(7 downto 0) := x"72";   -- 0x39 << 1, écriture

    constant LUT_SIZE : positive := 32;
    type lut_t is array (0 to LUT_SIZE - 1) of std_logic_vector(15 downto 0);

    -- registre & valeur
    constant LUT : lut_t := (
         0 => x"9803",   -- doit valoir 0x03
         1 => x"0100",   -- N = 6144 (audio)
         2 => x"0218",
         3 => x"0300",
         4 => x"1470",   -- nombre de canaux audio
         5 => x"1520",   -- entrée 4:4:4, synchros séparées
         6 => x"1630",   -- sortie 4:4:4, entrée 24 bits
         7 => x"1846",   -- conversion de couleur désactivée
         8 => x"4080",   -- General control packet
         9 => x"4110",   -- power-down désactivé
        10 => x"49A8",   -- dithering
        11 => x"5510",   -- RGB dans l'AVI infoframe
        12 => x"5608",   -- format actif
        13 => x"96F6",   -- interruptions
        14 => x"7307",
        15 => x"761F",
        16 => x"9803",
        17 => x"9902",
        18 => x"9AE0",
        19 => x"9C30",   -- PLL
        20 => x"9D61",
        21 => x"A2A4",
        22 => x"A3A4",
        23 => x"A504",
        24 => x"AB40",
        25 => x"AF16",   -- mode HDMI
        26 => x"BA60",   -- pas de délai d'horloge
        27 => x"D1FF",
        28 => x"DE10",
        29 => x"E460",
        30 => x"FA7D",
        31 => x"3C00"    -- VIC : la valeur est remplacée par le generic VIC (voir lut_entry)
    );

    function lut_entry(i : natural) return std_logic_vector is
    begin
        if i = LUT_SIZE - 1 then
            return x"3C" & std_logic_vector(to_unsigned(VIC, 8));
        end if;
        return LUT(i);
    end function;

    type state_t is (S_POWER, S_SEND, S_WAIT, S_READY);
    signal state : state_t;

    signal power_cnt : natural range 0 to STARTUP_CYCLES;
    signal idx       : natural range 0 to LUT_SIZE - 1;

    signal start : std_logic;
    signal frame : std_logic_vector(23 downto 0);
    signal done  : std_logic;
    signal nack  : std_logic;

    signal int_s0, int_s1 : std_logic;     -- synchroniseur

begin

    i2c : entity work.i2c_write3
        generic map (CLK_FREQ => CLK_FREQ, I2C_FREQ => I2C_FREQ)
        port map (
            clk => clk, reset_n => reset_n,
            start => start, frame => frame,
            busy => open, done => done, nack => nack,
            i2c_scl => i2c_scl, i2c_sda => i2c_sda
        );

    frame <= ADV7513_ADDR & lut_entry(idx);
    ready <= '1' when state = S_READY else '0';

    process (clk, reset_n)
    begin
        if reset_n = '0' then
            state     <= S_POWER;
            power_cnt <= 0;
            idx       <= 0;
            start     <= '0';
            int_s0    <= '1';
            int_s1    <= '1';
        elsif rising_edge(clk) then
            int_s0 <= hdmi_tx_int;
            int_s1 <= int_s0;
            start  <= '0';

            case state is

                when S_POWER =>
                    if power_cnt = STARTUP_CYCLES then
                        idx   <= 0;
                        state <= S_SEND;
                    else
                        power_cnt <= power_cnt + 1;
                    end if;

                when S_SEND =>
                    start <= '1';
                    state <= S_WAIT;

                when S_WAIT =>
                    if done = '1' then
                        if nack = '1' then
                            state <= S_SEND;            -- on recommence la même écriture
                        elsif idx = LUT_SIZE - 1 then
                            state <= S_READY;
                        else
                            idx   <= idx + 1;
                            state <= S_SEND;
                        end if;
                    end if;

                when S_READY =>
                    if int_s1 = '0' then
                        idx   <= 0;
                        state <= S_SEND;
                    end if;

            end case;
        end if;
    end process;

end architecture;

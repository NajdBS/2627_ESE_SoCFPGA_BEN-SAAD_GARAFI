-- encoder_avalon.vhd
-- Lecteur d'encodeur en quadrature avec interface Avalon-MM esclave.
--
-- Un seul registre de 32 bits (pas de bus d'adresse) :
--   lecture : renvoie le delta (signé, complément à 2) accumulé depuis la
--             lecture précédente, puis le remet à zéro.
--   écriture : ignorée.
--
-- Convention de sens : A en avance sur B => +1
--   AB : 00 -> 10 -> 11 -> 01 -> 00   (+1 par transition, soit +4 par cycle)
--   AB : 00 -> 01 -> 11 -> 10 -> 00   (-1 par transition)
--
-- Interface Avalon : readLatency = 0, pas de waitrequest.
-- readdata est donc valide dans le cycle où read est à '1'.

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity encoder_avalon is
    generic (
        -- Nombre de cycles d'horloge pendant lesquels une entrée doit rester
        -- stable pour être prise en compte (anti-rebond).
        -- 50 MHz * 1 ms = 50000 ; réduit dans le testbench.
        DEBOUNCE_CYCLES : positive := 50000
    );
    port (
        clk          : in  std_logic;
        reset_n      : in  std_logic;

        -- Avalon-MM esclave
        avs_read     : in  std_logic;
        avs_readdata : out std_logic_vector(31 downto 0);

        -- Conduit : signaux de l'encodeur (asynchrones)
        enc_a        : in  std_logic;
        enc_b        : in  std_logic
    );
end entity;

architecture rtl of encoder_avalon is

    -- Synchronisation + filtre anti-rebond d'un signal asynchrone
    component enc_filter is
        generic (N : positive);
        port (
            clk, reset_n : in  std_logic;
            d            : in  std_logic;
            q            : out std_logic
        );
    end component;

    signal a_f, b_f : std_logic;
    signal cur_ab   : std_logic_vector(1 downto 0);
    signal prev_ab  : std_logic_vector(1 downto 0);
    signal delta    : signed(31 downto 0);

begin

    fa : enc_filter generic map (N => DEBOUNCE_CYCLES)
        port map (clk => clk, reset_n => reset_n, d => enc_a, q => a_f);
    fb : enc_filter generic map (N => DEBOUNCE_CYCLES)
        port map (clk => clk, reset_n => reset_n, d => enc_b, q => b_f);

    cur_ab <= a_f & b_f;

    process (clk, reset_n)
        variable step : integer range -1 to 1;
    begin
        if reset_n = '0' then
            prev_ab <= "00";
            delta   <= (others => '0');
        elsif rising_edge(clk) then
            prev_ab <= cur_ab;

            -- Décodage de la transition prev_ab -> cur_ab.
            -- Les sauts de 2 états (00->11, 01->10...) sont invalides : ignorés.
            case prev_ab & cur_ab is
                when "0010" | "1011" | "1101" | "0100" => step := 1;
                when "0001" | "0111" | "1110" | "1000" => step := -1;
                when others                            => step := 0;
            end case;

            if avs_read = '1' then
                -- Lecture : on repart de zéro, mais on conserve un éventuel
                -- pas détecté dans ce même cycle (aucune perte).
                delta <= to_signed(step, 32);
            else
                delta <= delta + step;
            end if;
        end if;
    end process;

    avs_readdata <= std_logic_vector(delta);

end architecture;

----------------------------------------------------------------------
-- Double bascule de synchronisation + anti-rebond
----------------------------------------------------------------------
library ieee;
use ieee.std_logic_1164.all;

entity enc_filter is
    generic (N : positive := 50000);
    port (
        clk, reset_n : in  std_logic;
        d            : in  std_logic;
        q            : out std_logic
    );
end entity;

architecture rtl of enc_filter is
    signal s0, s1 : std_logic;
    signal stable : std_logic;
    signal cnt    : natural range 0 to N;
begin
    process (clk, reset_n)
    begin
        if reset_n = '0' then
            s0 <= '0'; s1 <= '0'; stable <= '0'; cnt <= 0;
        elsif rising_edge(clk) then
            s0 <= d;
            s1 <= s0;
            if s1 = stable then
                cnt <= 0;
            elsif cnt = N - 1 then
                stable <= s1;
                cnt    <= 0;
            else
                cnt <= cnt + 1;
            end if;
        end if;
    end process;
    q <= stable;
end architecture;
